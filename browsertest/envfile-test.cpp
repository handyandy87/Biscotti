// Checks parseEnvironment on the shapes an env.txt comes in:
//
//   envfile-test
//
// Exits 1 on any failure.

#include "envfile.h"

#include <cstdio>

namespace {

using Entries = std::vector<std::pair<std::string, std::string>>;

unsigned failures = 0;

void expect(const char* name, const std::string& text, const Entries& want)
{
    auto got = browsertest::parseEnvironment(text);
    if (got == want) {
        printf("PASS %s\n", name);
        return;
    }
    failures++;
    printf("FAIL %s: got %zu entries, wanted %zu\n", name, got.size(), want.size());
    for (auto& entry : got)
        printf("  got [%s] = [%s]\n", entry.first.c_str(), entry.second.c_str());
}

using Layered = std::vector<browsertest::EnvironmentLine>;

void expectLayers(const char* name, const std::string& content, const std::string& sd, const Layered& want)
{
    auto got = browsertest::layerEnvironment(content, sd);
    bool same = got.size() == want.size();
    for (size_t i = 0; same && i < got.size(); i++)
        same = got[i].key == want[i].key && got[i].value == want[i].value && got[i].fromContent == want[i].fromContent
            && got[i].overridden == want[i].overridden;
    if (same) {
        printf("PASS %s\n", name);
        return;
    }
    failures++;
    printf("FAIL %s: got %zu lines, wanted %zu\n", name, got.size(), want.size());
    for (auto& line : got)
        printf("  got [%s] = [%s] content %d overridden %d\n", line.key.c_str(), line.value.c_str(), line.fromContent, line.overridden);
}

} // namespace

int main()
{
    expect("empty file", "", {});
    expect("blank lines", "\n\n  \nA=1\n\n", { { "A", "1" } });
    expect("comments", "# WEBKIT_HTTP2=1\nA=1\n#B=2\n", { { "A", "1" } });
    expect("value with =", "URL=http://x/?a=b&c=d==\n", { { "URL", "http://x/?a=b&c=d==" } });
    expect("line without =", "nothing here\nA=1\n", { { "A", "1" } });
    expect("nothing before =", "=1\nA=1\n", { { "A", "1" } });
    expect("windows line endings", "A=1\r\nB=two\r\n\r\n# c\r\nC=3\r\n", { { "A", "1" }, { "B", "two" }, { "C", "3" } });
    expect("no trailing newline", "A=1\nB=2", { { "A", "1" }, { "B", "2" } });
    expect("empty value", "A=\nB=2\n", { { "A", "" }, { "B", "2" } });
    expect("empty value at the end", "A=", { { "A", "" } });
    expect("trailing spaces", "A=1  \n", { { "A", "1" } });
    expect("long value", "A=" + std::string(4000, 'x') + "\nB=2\n", { { "A", std::string(4000, 'x') }, { "B", "2" } });
    expect("later line kept in order", "A=1\nA=2\n", { { "A", "1" }, { "A", "2" } });
    expect("only a comment, no newline", "#A=1", {});

    expectLayers("layers: both empty", "", "", {});
    expectLayers("layers: content only", "A=1\nB=2\n", "", { { "A", "1", true, false }, { "B", "2", true, false } });
    expectLayers("layers: SD only", "", "A=1\n", { { "A", "1", false, false } });
    expectLayers("layers: different names", "A=1\n", "B=2\n", { { "A", "1", true, false }, { "B", "2", false, false } });
    expectLayers("layers: SD wins the same name", "A=1\nB=2\n", "A=0\n", { { "A", "1", true, true }, { "B", "2", true, false }, { "A", "0", false, false } });
    expectLayers("layers: empty SD value still wins", "A=1\n", "A=\n", { { "A", "1", true, true }, { "A", "", false, false } });
    expectLayers("layers: both parse alike", "# c\r\nA=x=y\r\nnothing\n", "=1\nB=2", { { "A", "x=y", true, false }, { "B", "2", false, false } });
    expectLayers("layers: repeated content name, both kept", "A=1\nA=2\n", "", { { "A", "1", true, false }, { "A", "2", true, false } });

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
