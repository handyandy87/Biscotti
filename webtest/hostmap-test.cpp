// Checks parseHostMap and mappedAddress on the shapes a HOST_MAP value comes in:
//
//   hostmap-test
//
// Exits 1 on any failure.

#include "hostmap.h"

#include <cstdio>

namespace {

unsigned failures = 0;

void expect(const char* name, const std::string& text, const webtest::HostMap& want)
{
    auto got = webtest::parseHostMap(text);
    if (got == want) {
        printf("PASS %s\n", name);
        return;
    }
    failures++;
    printf("FAIL %s: got %zu pairs, wanted %zu\n", name, got.size(), want.size());
    for (auto& entry : got)
        printf("  got [%s] = [%s]\n", entry.first.c_str(), entry.second.c_str());
}

void expectAddress(const char* name, const webtest::HostMap& map, const std::string& host, const std::string& want)
{
    auto got = webtest::mappedAddress(map, host);
    if (got == want) {
        printf("PASS %s\n", name);
        return;
    }
    failures++;
    printf("FAIL %s: got [%s], wanted [%s]\n", name, got.c_str(), want.c_str());
}

} // namespace

int main()
{
    expect("empty", "", {});
    expect("only separators", " , ,\t", {});
    expect("one pair", "www.example.com=192.0.2.1", { { "www.example.com", "192.0.2.1" } });
    expect("spaces and commas", "a.example=192.0.2.1 b.example=192.0.2.2,c.example=other.example",
        { { "a.example", "192.0.2.1" }, { "b.example", "192.0.2.2" }, { "c.example", "other.example" } });
    expect("doubled separators", "a.example=192.0.2.1,, b.example=192.0.2.2", { { "a.example", "192.0.2.1" }, { "b.example", "192.0.2.2" } });
    expect("pair without =", "a.example b.example=192.0.2.2", { { "b.example", "192.0.2.2" } });
    expect("no name", "=192.0.2.1 b.example=192.0.2.2", { { "b.example", "192.0.2.2" } });
    expect("no address", "a.example= b.example=192.0.2.2", { { "b.example", "192.0.2.2" } });
    expect("address with =", "a.example=x=y", { { "a.example", "x=y" } });

    auto map = webtest::parseHostMap("www.example.com=192.0.2.1 media.example.net=192.0.2.2");
    expectAddress("exact name", map, "www.example.com", "192.0.2.1");
    expectAddress("second name", map, "media.example.net", "192.0.2.2");
    expectAddress("no match", map, "example.org", "");
    expectAddress("no part of a name", map, "example.com", "");
    expectAddress("no longer name", map, "cdn.www.example.com", "");
    expectAddress("empty map", webtest::parseHostMap(""), "www.example.com", "");
    expectAddress("empty name", map, "", "");

    printf(failures ? "%u failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
