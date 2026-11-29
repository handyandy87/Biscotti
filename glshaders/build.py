"""Builds the GL layer's shader cache: every program TextureMapper can ask the console's GL layer
for, compiled ahead of time with CafeGLSL, since there's no GLSL compiler on the console.

  build.py <webkit tree> <glslcompiler command> <out file>

TextureMapper writes its shaders at run time from option bits, in
TextureMapperShaderProgram::create(). This takes that function's templates, and the order it puts
them together in, straight from the WebKit tree. A small C++ program built from them writes the
sources for each set of options TextureMapper's draws ask for, byte for byte what create() writes
for a GLES 2 context. The GL layer finds a program by the hash of its two sources, so a source that
comes out different from what TextureMapper hands over at run time is a miss, and the GL layer
logs it.

Each vertex shader gets one change before it's compiled. Its main() gets renamed, and a new main()
calls it and then flips y in clip space. GL puts a framebuffer's first row at the bottom of clip
space and GX2 puts it at the top, and the flip keeps everything else the way GL has it. The hash is
of the source without the flip.

clear.vert and clear.frag next to this are the GL layer's own program for glClear, stored under
hashes 0 and 0, and copy.vert and copy.frag its program for copying one texture into another,
under 0 and 1.

The cache, all big-endian: "GLSC", the entry count, then per entry the vertex source's hash, the
fragment source's hash, and the offset and size of a GFD file holding the pair. Entries are sorted
by the two hashes, and each GFD file starts on a 64-byte boundary.
"""

import concurrent.futures
import itertools
import os
import re
import shlex
import struct
import subprocess
import sys
import tempfile

FILTERS = ["GrayscaleFilter", "SepiaFilter", "SaturateFilter", "HueRotateFilter", "InvertFilter",
           "BrightnessFilter", "ContrastFilter", "OpacityFilter"]

# The statements create() puts a program's sources together with, in order, for a context under
# GLES 3. A tree whose create() reads differently needs this script looked at again.
ASSEMBLY = [
    "vertexShaderBuilder.append(optionsApplierBuilder.toString());",
    "vertexShaderBuilder.append(unsafeSpan(vertexTemplateLT320Vars));",
    "vertexShaderBuilder.append(unsafeSpan(vertexTemplateCommon));",
    "fragmentShaderBuilder.append(optionsApplierBuilder.toString());",
    "fragmentShaderBuilder.append(unsafeSpan(GLSL_DIRECTIVE(define GaussianKernelHalfSize u_gaussianKernelHalfSize)));",
    "fragmentShaderBuilder.append(unsafeSpan(GLSL_DIRECTIVE(define GaussianKernelHalfSize GAUSSIAN_KERNEL_MAX_HALF_SIZE)));",
    "fragmentShaderBuilder.append(unsafeSpan(fragmentTemplateHeaderCommon));",
    "fragmentShaderBuilder.append(unsafeSpan(fragmentTemplateLT320Vars));",
    "fragmentShaderBuilder.append(unsafeSpan(fragmentTemplateCommon));",
]

FLIP_START = "#define main texmap_main\n"
FLIP_END = "\n#undef main\nvoid main()\n{\n    texmap_main();\n    gl_Position.y = -gl_Position.y;\n}\n"


def fail(message):
    sys.exit(f"build.py: {message}")


def fnv1a64(data):
    value = 0xcbf29ce484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001b3) & 0xffffffffffffffff
    return value


def read_program_source(tree):
    texmap = os.path.join(tree, "Source/WebCore/platform/graphics/texmap")
    with open(os.path.join(texmap, "TextureMapperShaderProgram.cpp")) as file:
        source = file.read()
    with open(os.path.join(texmap, "TextureMapperShaderProgram.h")) as file:
        header = file.read()

    start = source.find("#define STRINGIFY(")
    create = source.find("Ref<TextureMapperShaderProgram> TextureMapperShaderProgram::create(")
    if start < 0 or create < 0 or create < start:
        fail("TextureMapperShaderProgram.cpp no longer has its templates ahead of create()")
    templates = source[start:create]
    body = source[create:source.find("\n}\n", create)]

    appliers = re.findall(r"SET_APPLIER_FROM_OPTIONS\((\w+)\);", body)
    appends = [line.strip() for line in body.splitlines() if "Builder.append(" in line and "SET_APPLIER" not in line
               and "optionsApplierBuilder.append" not in line]
    if appends != ASSEMBLY:
        fail("create() puts its sources together differently now:\n  " + "\n  ".join(appends))
    if "glVersion >= 300" not in body:
        fail("create() no longer picks the kernel size by GL version")

    enum = re.search(r"enum Option \{(.*?)\};", header, re.S)
    if not enum:
        fail("TextureMapperShaderProgram.h has no Option enum")
    options = {name: int(bit) for name, bit in re.findall(r"(\w+)\s*=\s*1L\s*<<\s*(\d+)", enum.group(1))}
    missing = [name for name in appliers if name not in options]
    if missing:
        fail("appliers with no option bit: " + ", ".join(missing))
    return templates, appliers, options


def assembler_source(templates, appliers, options):
    lines = [
        "#include <cstdio>",
        "#include <cstdlib>",
        "#include <string>",
        templates,
        "static void writeFile(const std::string& path, const std::string& text)",
        "{",
        "    FILE* file = fopen(path.c_str(), \"wb\");",
        "    if (!file || fwrite(text.data(), 1, text.size(), file) != text.size())",
        "        exit(1);",
        "    fclose(file);",
        "}",
        "int main(int argc, char** argv)",
        "{",
        "    for (int index = 2; index < argc; ++index) {",
        "        unsigned long options = strtoul(argv[index], nullptr, 16);",
        "        std::string applier;",
    ]
    for name in appliers:
        lines.append(f"        applier += (options & (1UL << {options[name]})) ? ENABLE_APPLIER({name}) : DISABLE_APPLIER({name});")
    lines += [
        "        std::string vertex = applier + vertexTemplateLT320Vars + vertexTemplateCommon;",
        "        std::string fragment = applier + GLSL_DIRECTIVE(define GaussianKernelHalfSize GAUSSIAN_KERNEL_MAX_HALF_SIZE)",
        "            + fragmentTemplateHeaderCommon + fragmentTemplateLT320Vars + fragmentTemplateCommon;",
        "        std::string base = std::string(argv[1]) + \"/\" + argv[index];",
        "        writeFile(base + \".vert\", vertex);",
        "        writeFile(base + \".frag\", fragment);",
        "    }",
        "    return 0;",
        "}",
    ]
    return "\n".join(lines) + "\n"


def option_sets(options):
    def mask(names):
        return sum(1 << options[name] for name in names)

    def subsets(names):
        return [list(combo) for count in range(len(names) + 1) for combo in itertools.combinations(names, count)]

    sets = set()
    # drawTexture(): TextureRGB, or a filter pass left for the draw, which brings TextureRGB with it.
    # ManualRepeat never comes up, since the GL layer has OES_texture_npot.
    for base in [["TextureRGB"]] + [["TextureRGB", name] for name in FILTERS]:
        for extra in subsets(["Opacity", "Antialiasing", "RoundedRectClip", "Premultiply"]):
            sets.add(mask(base + extra))
    # drawTextureSemiPlanarYUV(), for NV12, which is what the console's decoder writes.
    for base in [["TextureNV12"]] + [["TextureNV12", "TextureRGB", name] for name in FILTERS]:
        for extra in subsets(["Opacity", "Antialiasing", "RoundedRectClip"]):
            sets.add(mask(base + extra))
    # drawSolidColor(), and SolidColor alone for drawBorder() and the stencil clips.
    for extra in subsets(["Antialiasing", "RoundedRectClip"]):
        sets.add(mask(["SolidColor"] + extra))
    # The filters' own passes.
    for names in (["TextureCopy"], ["BlurFilter"], ["AlphaBlur"], ["AlphaToShadow", "ContentTexture"]):
        sets.add(mask(names))
    return sorted(sets)


def compile_pair(glslc, work, name, vertex, fragment):
    vertex_path = os.path.join(work, name + ".flip.vert")
    with open(vertex_path, "wb") as file:
        file.write(FLIP_START.encode() + vertex + FLIP_END.encode())
    fragment_path = os.path.join(work, name + ".frag.glsl")
    with open(fragment_path, "wb") as file:
        file.write(fragment)
    out = os.path.join(work, name + ".gsh")
    run = subprocess.run(glslc + ["--uniform-mode", "register", "-vs", vertex_path, "-ps", fragment_path, "-o", out],
                         capture_output=True, text=True)
    if run.returncode or not os.path.exists(out) or "GX2_SHADER_MODE_UNIFORM_REGISTER" not in run.stdout + run.stderr:
        fail(f"{name} didn't compile:\n{run.stdout}{run.stderr}")
    with open(out, "rb") as file:
        return file.read()


def main():
    if len(sys.argv) != 4:
        fail("usage: build.py <webkit tree> <glslcompiler command> <out file>")
    tree, glslc, out_path = sys.argv[1], shlex.split(sys.argv[2]), sys.argv[3]
    here = os.path.dirname(os.path.abspath(__file__))
    templates, appliers, options = read_program_source(tree)
    sets = option_sets(options)

    with tempfile.TemporaryDirectory() as work:
        assembler = os.path.join(work, "assemble")
        with open(assembler + ".cpp", "w") as file:
            file.write(assembler_source(templates, appliers, options))
        subprocess.run(["c++", "-std=c++17", "-w", "-o", assembler, assembler + ".cpp"], check=True)
        names = [f"{options_mask:08x}" for options_mask in sets]
        subprocess.run([assembler, work] + names, check=True)

        programs = []
        for name in names:
            with open(os.path.join(work, name + ".vert"), "rb") as file:
                vertex = file.read()
            with open(os.path.join(work, name + ".frag"), "rb") as file:
                fragment = file.read()
            programs.append((name, vertex, fragment, fnv1a64(vertex), fnv1a64(fragment)))
        for name, fragment_hash in (("clear", 0), ("copy", 1)):
            with open(os.path.join(here, name + ".vert"), "rb") as file:
                own_vertex = file.read()
            with open(os.path.join(here, name + ".frag"), "rb") as file:
                own_fragment = file.read()
            programs.append((name, own_vertex, own_fragment, 0, fragment_hash))

        keys = [(vertex_hash, fragment_hash) for _, _, _, vertex_hash, fragment_hash in programs]
        if len(set(keys)) != len(keys):
            fail("two programs came out with the same hashes")

        with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
            compiled = list(pool.map(lambda program: compile_pair(glslc, work, program[0], program[1], program[2]), programs))

    entries = sorted(zip(keys, compiled))
    header_size = 8 + 24 * len(entries)
    offset = (header_size + 63) & ~63
    table = []
    data = bytearray()
    for (vertex_hash, fragment_hash), gfd in entries:
        start = offset + len(data)
        table.append(struct.pack(">QQII", vertex_hash, fragment_hash, start, len(gfd)))
        data += gfd
        data += bytes(-len(data) % 64)
    blob = b"GLSC" + struct.pack(">I", len(entries)) + b"".join(table)
    blob += bytes(offset - len(blob)) + data
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as file:
        file.write(blob)
    print(f"{len(entries)} programs, {len(blob) // 1024} KiB, in {out_path}")


main()
