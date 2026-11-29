"""Writes a GX2 shader file (.gsh) as a C++ header holding its bytes, which the screen hands to
WHBGfxLoadGFDShaderGroup.

  gsh2h.py <file.gsh> <array name> <what it was compiled from> > header.h
"""
import sys

path, name, sources = sys.argv[1:4]
with open(path, "rb") as file:
    data = file.read()
print(f"// Made by make shaders from {sources} with CafeGLSL 1.0.0-rc1. Change the GLSL and run it again.")
print()
print("#pragma once")
print()
print(f"alignas(64) static const unsigned char {name}[] = {{")
for start in range(0, len(data), 16):
    print("    " + ", ".join(f"0x{byte:02x}" for byte in data[start:start + 16]) + ",")
print("};")
