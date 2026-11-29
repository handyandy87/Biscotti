// Mac check for TrustFolder: which files in <data dir>/trust/ go to the add function, in what
// order, and that a refused file, a missing folder and files that aren't PEMs are skipped.
//
//   make trust-folder-test

#include "TrustFolder.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

using namespace Biscotti::TrustFolder;

static int failures;

static bool check(bool ok, const char* name, const std::string& detail = { })
{
    printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name, detail.empty() ? "" : ": ", detail.c_str());
    if (!ok)
        ++failures;
    return ok;
}

static void write(const std::string& path, const std::string& text)
{
    std::ofstream(path, std::ios::binary) << text;
}

static constexpr const char* kGood = "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n";

int main()
{
    std::string pattern = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp") + "/trust-folder-test-XXXXXX";
    std::string root = mkdtemp(pattern.data());
    std::string dir = root + "/trust";

    std::vector<std::string> lines;
    auto log = [&](const std::string& line) { lines.push_back(line); };
    std::vector<std::string> offered;
    // Takes a file with a certificate marker in it, the way addTrustRoots turns down one without.
    Add add = [&](const std::string& path, std::string& what) {
        offered.push_back(path.substr(path.rfind('/') + 1));
        std::ifstream in(path, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (text.find("BEGIN CERTIFICATE") == std::string::npos) {
            what = "no certificates in " + path;
            return false;
        }
        what = "1 root from " + path;
        return true;
    };

    auto none = loadAll(dir, add, log);
    check(!none.folder && !none.tried && lines.empty() && offered.empty(), "no folder: nothing tried, nothing logged");

    mkdir(dir.c_str(), 0755);
    auto empty = loadAll(dir, add, log);
    check(empty.folder && !empty.tried && lines.empty(), "an empty folder: nothing tried");

    write(dir + "/b-private.pem", kGood);
    write(dir + "/a-lab.PEM", kGood);
    write(dir + "/junk.pem", "this is not a certificate\n");
    write(dir + "/notes.txt", kGood);
    write(dir + "/server.crt", kGood);
    write(dir + "/.hidden.pem", kGood);
    write(dir + "/.pem", kGood);
    mkdir((dir + "/folder.pem").c_str(), 0755);
    mkdir((dir + "/sub").c_str(), 0755);
    write(dir + "/sub/inner.pem", kGood);

    auto result = loadAll(dir, add, log);
    check(result.folder && result.tried == 3 && result.added == 2 && result.skipped == 1, "three PEMs tried, two taken, one skipped",
        std::to_string(result.tried) + "/" + std::to_string(result.added) + "/" + std::to_string(result.skipped));
    check(offered == std::vector<std::string>({ "a-lab.PEM", "b-private.pem", "junk.pem" }), "only *.pem files, by name, any case");
    check(lines.size() == 3, "one line per file", std::to_string(lines.size()));
    check(lines.size() == 3 && lines[2].find("skipped " + dir + "/junk.pem") != std::string::npos
            && lines[2].find("no certificates") != std::string::npos,
        "the junk file's line names it and says why");

    lines.clear();
    offered.clear();
    write(dir + "/big.pem", std::string(kMaxFileBytes + 1, 'x'));
    auto big = loadAll(dir, add, log);
    check(big.skipped == 2 && big.added == 2 && std::find(offered.begin(), offered.end(), "big.pem") == offered.end(),
        "a file over 1 MiB is skipped without being handed over");
    unlink((dir + "/big.pem").c_str());

    lines.clear();
    offered.clear();
    for (size_t i = 0; i < kMaxFiles; ++i)
        write(dir + "/c" + std::to_string(100 + i) + ".pem", kGood);
    auto many = loadAll(dir, add, log);
    check(many.tried == kMaxFiles && offered.size() == kMaxFiles && lines.size() == kMaxFiles + 1, "past 32 files, the first 32 are read and one line says so");

    check(pemFiles(root + "/nothing").empty(), "pemFiles on a missing folder is empty");
    check(!hasPemName("pem") && !hasPemName(".pem") && hasPemName("a.pem") && hasPemName("A.PEM"), "name rule");

    // A bundle whose save fails takes the file back out, so the next try of it saves again.
    Bundle bundle;
    bundle.roots = "engine";
    std::string saved;
    bool saveWorks = false;
    auto save = [&](const std::string& roots) {
        if (saveWorks)
            saved = roots;
        return saveWorks;
    };
    check(!bundle.add("a.pem", "A", save) && bundle.roots == "engine" && !bundle.has("a.pem"), "a failed save leaves the bundle as it was");
    saveWorks = true;
    check(bundle.add("a.pem", "A", save) && saved == "engine\nA" && bundle.has("a.pem"), "the file added again is saved", saved);
    check(bundle.add("b.pem", "B", save) && saved == "engine\nA\nB" && bundle.files.size() == 2, "files go in the order they came", saved);

    if (system(("rm -rf '" + root + "'").c_str()))
        printf("couldn't remove %s\n", root.c_str());
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
