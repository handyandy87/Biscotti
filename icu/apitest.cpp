// apitest <icudt70l.dat>: loads an ICU data package the way the engine does (whole file,
// udata_setCommonData) and runs the ICU calls WebKit, JSC and the port make. Each check is
// marked kept (must work with the trimmed data) or dropped (expected to fail or fall back).
// Prints one line per check; exits 1 if a kept check fails.
#include "ICUData.h"

#include <unicode/brkiter.h>
#include <unicode/ubrk.h>
#include <unicode/ucal.h>
#include <unicode/ucnv.h>
#include <unicode/ucol.h>
#include <unicode/ucsdet.h>
#include <unicode/ucurr.h>
#include <unicode/udat.h>
#include <unicode/udata.h>
#include <unicode/udatpg.h>
#include <unicode/udisplaycontext.h>
#include <unicode/uidna.h>
#include <unicode/uldnames.h>
#include <unicode/ulistformatter.h>
#include <unicode/uloc.h>
#include <unicode/unorm2.h>
#include <unicode/unumberformatter.h>
#include <unicode/upluralrules.h>
#include <unicode/ureldatefmt.h>
#include <unicode/uscript.h>
#include <unicode/uspoof.h>
#include <unicode/ustring.h>
#include <unicode/uchar.h>
#include <unicode/ubidi.h>
#include <unicode/unistr.h>
#include <unicode/utmscale.h>
#include <unicode/utext.h>
#include <unicode/udateintervalformat.h>
#include <unicode/unumberrangeformatter.h>
#include <unicode/uenum.h>
#include <unicode/unum.h>
#include <unicode/usearch.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static int failures = 0;
static int keptPassed = 0;
static int droppedFailed = 0;
static int droppedWorked = 0;

enum Want { KEPT, DROPPED };

static std::string utf8(const UChar* s, int32_t length = -1)
{
    char buffer[1024];
    int32_t out = 0;
    UErrorCode error = U_ZERO_ERROR;
    u_strToUTF8(buffer, sizeof(buffer), &out, s, length, &error);
    return U_SUCCESS(error) ? std::string(buffer, out) : std::string("?");
}

static std::vector<UChar> u16(const char* s)
{
    std::vector<UChar> buffer(strlen(s) * 2 + 2);
    int32_t out = 0;
    UErrorCode error = U_ZERO_ERROR;
    u_strFromUTF8(buffer.data(), buffer.size(), &out, s, -1, &error);
    buffer.resize(out + 1);
    buffer[out] = 0;
    return buffer;
}

// ok is whether the call did what the full data does.
static void report(const char* area, Want want, const std::string& what, bool ok, const std::string& detail)
{
    const char* verdict;
    if (want == KEPT) {
        verdict = ok ? "PASS" : "FAIL";
        if (ok)
            keptPassed++;
        else
            failures++;
    } else {
        verdict = ok ? "still works" : "lost";
        if (ok)
            droppedWorked++;
        else
            droppedFailed++;
    }
    printf("%-8s %-7s %-11s %-34s %s\n", area, want == KEPT ? "kept" : "dropped", verdict, what.c_str(), detail.c_str());
}

static void converter(Want want, const char* name, const char* sample)
{
    UErrorCode error = U_ZERO_ERROR;
    UConverter* cnv = ucnv_open(name, &error);
    std::string detail = u_errorName(error);
    bool ok = U_SUCCESS(error);
    if (ok) {
        UChar out[64];
        int32_t n = ucnv_toUChars(cnv, out, 64, sample, strlen(sample), &error);
        ok = U_SUCCESS(error);
        detail = ok ? utf8(out, n) : u_errorName(error);
        ucnv_close(cnv);
    }
    report("ucnv", want, name, ok, detail);
}

static int countBreaks(UBreakIteratorType type, const char* locale, const char* text, std::string& pieces, UErrorCode& error)
{
    auto s = u16(text);
    UBreakIterator* bi = ubrk_open(type, locale, s.data(), -1, &error);
    if (U_FAILURE(error))
        return -1;
    int count = 0;
    int32_t start = ubrk_first(bi);
    for (int32_t end = ubrk_next(bi); end != UBRK_DONE; start = end, end = ubrk_next(bi)) {
        pieces += utf8(s.data() + start, end - start) + "|";
        count++;
    }
    ubrk_close(bi);
    return count;
}

static void breaks(Want want, const char* what, UBreakIteratorType type, const char* locale, const char* text, int expected)
{
    UErrorCode error = U_ZERO_ERROR;
    std::string pieces;
    int n = countBreaks(type, locale, text, pieces, error);
    bool ok = U_SUCCESS(error) && n == expected;
    report("ubrk", want, what, ok, U_FAILURE(error) ? u_errorName(error) : std::to_string(n) + " pieces: " + pieces);
}

static std::string formatDate(const char* locale, const char* skeleton, UDate when, UErrorCode& error, const char* zone = "UTC")
{
    auto sk = u16(skeleton);
    auto tz = u16(zone);
    UDateTimePatternGenerator* gen = udatpg_open(locale, &error);
    if (U_FAILURE(error))
        return "";
    UChar pattern[128];
    int32_t len = udatpg_getBestPattern(gen, sk.data(), -1, pattern, 128, &error);
    udatpg_close(gen);
    UDateFormat* df = udat_open(UDAT_PATTERN, UDAT_PATTERN, locale, tz.data(), -1, pattern, len, &error);
    if (U_FAILURE(error))
        return "";
    UChar out[256];
    int32_t n = udat_format(df, when, out, 256, nullptr, &error);
    udat_close(df);
    return utf8(out, n);
}

static void dateFormat(Want want, const char* locale, const char* skeleton, const char* expected, const char* zone = "UTC")
{
    UErrorCode error = U_ZERO_ERROR;
    // 2026-09-29 12:34:56 UTC
    std::string s = formatDate(locale, skeleton, 1790685296000.0, error, zone);
    bool ok = U_SUCCESS(error) && s == expected;
    report("udat", want, std::string(locale) + " " + skeleton, ok, U_FAILURE(error) ? u_errorName(error) : s);
}

static std::string formatNumber(const char* locale, const char* skeleton, double value, UErrorCode& error)
{
    auto sk = u16(skeleton);
    UNumberFormatter* f = unumf_openForSkeletonAndLocale(sk.data(), -1, locale, &error);
    UFormattedNumber* r = unumf_openResult(&error);
    if (U_FAILURE(error))
        return "";
    unumf_formatDouble(f, value, r, &error);
    UChar out[128];
    int32_t n = unumf_resultToString(r, out, 128, &error);
    unumf_closeResult(r);
    unumf_close(f);
    return U_SUCCESS(error) ? utf8(out, n) : "";
}

static void numberFormat(Want want, const char* locale, const char* skeleton, double value, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    std::string s = formatNumber(locale, skeleton, value, error);
    bool ok = U_SUCCESS(error) && s == expected;
    report("unumf", want, std::string(locale) + " " + skeleton, ok, U_FAILURE(error) ? u_errorName(error) : s);
}

static void collation(Want want, const char* locale, const char* a, const char* b, UCollationResult expected)
{
    UErrorCode error = U_ZERO_ERROR;
    UCollator* c = ucol_open(locale, &error);
    std::string detail = u_errorName(error);
    bool ok = U_SUCCESS(error);
    if (ok) {
        auto ua = u16(a);
        auto ub = u16(b);
        UCollationResult r = ucol_strcoll(c, ua.data(), -1, ub.data(), -1);
        const char* actual = ucol_getLocaleByType(c, ULOC_ACTUAL_LOCALE, &error);
        ok = r == expected;
        detail = std::string(a) + (r < 0 ? " < " : r > 0 ? " > " : " = ") + b + " (actual locale " + (actual ? actual : "?") + ", " + u_errorName(error) + ")";
        ucol_close(c);
    }
    report("ucol", want, locale, ok, detail);
}

static void plural(Want want, const char* locale, double n, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    UPluralRules* p = uplrules_open(locale, &error);
    UChar out[32];
    int32_t len = U_SUCCESS(error) ? uplrules_select(p, n, out, 32, &error) : 0;
    std::string s = U_SUCCESS(error) ? utf8(out, len) : u_errorName(error);
    if (p)
        uplrules_close(p);
    report("uplrules", want, std::string(locale) + " " + std::to_string((int)n), s == expected, s);
}

static void relativeTime(Want want, const char* locale, double offset, URelativeDateTimeUnit unit, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    URelativeDateTimeFormatter* f = ureldatefmt_open(locale, nullptr, UDAT_STYLE_LONG, UDISPCTX_CAPITALIZATION_NONE, &error);
    UChar out[128];
    int32_t len = U_SUCCESS(error) ? ureldatefmt_formatNumeric(f, offset, unit, out, 128, &error) : 0;
    std::string s = U_SUCCESS(error) ? utf8(out, len) : u_errorName(error);
    if (f)
        ureldatefmt_close(f);
    report("ureldate", want, locale, s == expected, s);
}

static void listFormat(Want want, const char* locale, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    UListFormatter* f = ulistfmt_openForType(locale, ULISTFMT_TYPE_AND, ULISTFMT_WIDTH_WIDE, &error);
    auto a = u16("A");
    auto b = u16("B");
    auto c = u16("C");
    const UChar* items[] = { a.data(), b.data(), c.data() };
    int32_t lengths[] = { -1, -1, -1 };
    UChar out[128];
    int32_t len = U_SUCCESS(error) ? ulistfmt_format(f, items, lengths, 3, out, 128, &error) : 0;
    std::string s = U_SUCCESS(error) ? utf8(out, len) : u_errorName(error);
    if (f)
        ulistfmt_close(f);
    report("ulistfmt", want, locale, s == expected, s);
}

static void displayName(Want want, const char* locale, const char* type, const char* code, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    ULocaleDisplayNames* dn = uldn_open(locale, ULDN_STANDARD_NAMES, &error);
    UChar out[128];
    int32_t len = 0;
    if (U_SUCCESS(error)) {
        if (!strcmp(type, "language"))
            len = uldn_languageDisplayName(dn, code, out, 128, &error);
        else if (!strcmp(type, "region"))
            len = uldn_regionDisplayName(dn, code, out, 128, &error);
        else
            len = uldn_scriptDisplayName(dn, code, out, 128, &error);
        uldn_close(dn);
    }
    std::string s = U_SUCCESS(error) ? utf8(out, len) : u_errorName(error);
    report("uldn", want, std::string(locale) + " " + type + " " + code, s == expected, s);
}

static void currencyName(Want want, const char* locale, const char* code, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    auto c = u16(code);
    UBool isChoice = false;
    int32_t len = 0;
    const UChar* name = ucurr_getName(c.data(), locale, UCURR_LONG_NAME, &isChoice, &len, &error);
    std::string s = U_SUCCESS(error) ? utf8(name, len) : u_errorName(error);
    report("ucurr", want, std::string(locale) + " " + code, s == expected, s);
}

static void zoneName(Want want, const char* locale, const char* zone, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    auto z = u16(zone);
    UCalendar* cal = ucal_open(z.data(), -1, locale, UCAL_GREGORIAN, &error);
    UChar out[128];
    int32_t len = 0;
    if (U_SUCCESS(error)) {
        ucal_setMillis(cal, 1790685296000.0, &error);
        len = ucal_getTimeZoneDisplayName(cal, UCAL_STANDARD, locale, out, 128, &error);
        ucal_close(cal);
    }
    std::string s = U_SUCCESS(error) ? utf8(out, len) : u_errorName(error);
    report("ucal", want, std::string(locale) + " " + zone, s == expected, s);
}

static void normalize(Want want, const char* what, const UNormalizer2* (*get)(UErrorCode*), const char* in, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    const UNormalizer2* n = get(&error);
    std::string s = u_errorName(error);
    if (U_SUCCESS(error)) {
        auto u = u16(in);
        UChar out[64];
        int32_t len = unorm2_normalize(n, u.data(), -1, out, 64, &error);
        s = U_SUCCESS(error) ? utf8(out, len) : u_errorName(error);
    }
    report("unorm2", want, what, s == expected, s);
}

static void idna(Want want, const char* in, const char* expected)
{
    UErrorCode error = U_ZERO_ERROR;
    UIDNA* idna = uidna_openUTS46(UIDNA_CHECK_BIDI | UIDNA_CHECK_CONTEXTJ | UIDNA_NONTRANSITIONAL_TO_ASCII, &error);
    std::string s = u_errorName(error);
    if (U_SUCCESS(error)) {
        auto u = u16(in);
        UChar out[128];
        UIDNAInfo info = UIDNA_INFO_INITIALIZER;
        int32_t len = uidna_nameToASCII(idna, u.data(), -1, out, 128, &info, &error);
        s = U_SUCCESS(error) && !info.errors ? utf8(out, len) : std::string(u_errorName(error)) + " errors " + std::to_string(info.errors);
        uidna_close(idna);
    }
    report("uidna", want, in, s == expected, s);
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: apitest icudt70l.dat\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "rb");
    if (!file) {
        perror(argv[1]);
        return 2;
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    void* data = malloc(size);
    fread(data, 1, size, file);
    fclose(file);
    UErrorCode error = U_ZERO_ERROR;
    Biscotti::installICUData(data, error);
    printf("data %s: %ld bytes, %s\n", argv[1], size, u_errorName(error));
    if (U_FAILURE(error))
        return 2;
    // The engine never sets a default locale, and newlib's environment has no LANG, so ICU's
    // default is en_US_POSIX. Pin it to what JSC sees.
    uloc_setDefault("en_US", &error);

    // Converters. UTF-8/16, Latin-1 and windows-1252 and the single-byte WHATWG encodings are
    // WebKit's own code. TextCodecCJK builds its Shift_JIS/EUC-JP/ISO-2022-JP, Big5, EUC-KR and
    // GBK/gb18030 tables from the ICU converters opened here by the names it uses, and
    // TextCodecICU decodes the rest of its list through ICU.
    converter(KEPT, "UTF-8", "caf\xc3\xa9");
    converter(KEPT, "UTF-16BE", "\x00h\x00i");
    converter(KEPT, "ISO-8859-1", "caf\xe9");
    converter(KEPT, "US-ASCII", "plain");
    converter(KEPT, "EUC-JP", "\xc6\xfc\xcb\xdc");
    converter(KEPT, "Big-5", "\xa4\xa4\xa4\xe5");
    converter(KEPT, "windows-949", "\xc7\xd1\xb1\xdb");
    converter(KEPT, "gb18030", "\xd6\xd0\xce\xc4");
    const char* icuCodecs[] = { "ISO-8859-2", "ISO-8859-4", "ISO-8859-5", "ISO-8859-10", "ISO-8859-13",
        "ISO-8859-14", "ISO-8859-15", "KOI8-R", "macintosh", "windows-1250", "windows-1251", "windows-1254",
        "windows-1256", "windows-1258", "x-mac-cyrillic", "x-mac-greek", "x-mac-centraleurroman", "x-mac-turkish" };
    for (const char* name : icuCodecs) {
        UErrorCode e = U_ZERO_ERROR;
        const char* canonical = ucnv_getCanonicalName(name, "IANA", &e);
        converter(KEPT, canonical ? canonical : name, "\xc0\xe9z");
    }
    // Not WHATWG encodings; EUC-TW is the only one WebKit lists.
    converter(DROPPED, "EUC-TW", "\xc4\xa1");
    converter(DROPPED, "ISO-2022-CN", "plain");
    converter(DROPPED, "ibm-37", "\xc1");
    // windows-874 is WebKit's own single-byte codec, so its ICU table goes too.
    converter(DROPPED, "windows-874", "\xca\xc7");
    printf("ucnv_countAvailable: %d\n", ucnv_countAvailable());

    // Break iterators. Line and grapheme rules are kept for every script; dictionaries only
    // for Thai.
    breaks(KEPT, "grapheme en", UBRK_CHARACTER, "en", "e\xcc\x81\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd!", 3);
    breaks(KEPT, "word en", UBRK_WORD, "en", "Hello, big world.", 7);
    // WebKit's static iterators pass setlocale(LC_MESSAGES), "C" on newlib, which ICU turns
    // into en_US_POSIX (word_POSIX.brk).
    breaks(KEPT, "word C", UBRK_WORD, "C", "Hello, big world.", 7);
    breaks(KEPT, "word en_US_POSIX", UBRK_WORD, "en_US_POSIX", "3.5 apples", 3);
    breaks(KEPT, "sentence en", UBRK_SENTENCE, "en", "One. Two? Three!", 3);
    breaks(KEPT, "line en", UBRK_LINE, "en", "The quick brown fox", 4);
    breaks(KEPT, "line ja", UBRK_LINE, "ja", "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe3\x81\xae\xe6\x96\x87\xe7\xab\xa0\xe3\x80\x82", 6);
    breaks(KEPT, "line ja@lb=strict", UBRK_LINE, "ja@lb=strict", "\xe3\x81\x82\xe3\x81\x81\xe3\x81\x84", 2);
    breaks(KEPT, "line ja@lb=loose", UBRK_LINE, "ja@lb=loose", "\xe3\x81\x82\xe3\x81\x81\xe3\x81\x84", 3);
    breaks(KEPT, "line zh", UBRK_LINE, "zh", "\xe4\xb8\xad\xe6\x96\x87\xe6\x8d\xa2\xe8\xa1\x8c", 4);
    // สวัสดีครับ = "hello" (สวัสดี + ครับ), needs thaidict.
    breaks(KEPT, "line th (thaidict)", UBRK_LINE, "th", "\xe0\xb8\xaa\xe0\xb8\xa7\xe0\xb8\xb1\xe0\xb8\xaa\xe0\xb8\x94\xe0\xb8\xb5\xe0\xb8\x84\xe0\xb8\xa3\xe0\xb8\xb1\xe0\xb8\x9a", 2);
    breaks(KEPT, "word th (thaidict)", UBRK_WORD, "th", "\xe0\xb8\xaa\xe0\xb8\xa7\xe0\xb8\xb1\xe0\xb8\xaa\xe0\xb8\x94\xe0\xb8\xb5\xe0\xb8\x84\xe0\xb8\xa3\xe0\xb8\xb1\xe0\xb8\x9a", 2);
    // 日本語の文章 = 日本語|の|文章 with cjdict; without, each ideograph run stays whole.
    breaks(DROPPED, "word ja (cjdict)", UBRK_WORD, "ja", "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe3\x81\xae\xe6\x96\x87\xe7\xab\xa0", 3);
    // 中文分词测试 = 中文|分词|测试 with cjdict.
    breaks(DROPPED, "word zh (cjdict)", UBRK_WORD, "zh", "\xe4\xb8\xad\xe6\x96\x87\xe5\x88\x86\xe8\xaf\x8d\xe6\xb5\x8b\xe8\xaf\x95", 3);
    // ພາສາລາວ = ພາສາ|ລາວ, Lao line break.
    breaks(DROPPED, "line lo (laodict)", UBRK_LINE, "lo", "\xe0\xba\x9e\xe0\xba\xb2\xe0\xba\xaa\xe0\xba\xb2\xe0\xba\xa5\xe0\xba\xb2\xe0\xba\xa7", 2);
    // សួស្តីពិភពលោក = សួស្តី|ពិភពលោក, Khmer line break.
    breaks(DROPPED, "line km (khmerdict)", UBRK_LINE, "km", "\xe1\x9e\x9f\xe1\x9e\xbd\xe1\x9e\x9f\xe1\x9f\x92\xe1\x9e\x8f\xe1\x9e\xb8\xe1\x9e\x96\xe1\x9e\xb7\xe1\x9e\x97\xe1\x9e\x96\xe1\x9e\x9b\xe1\x9f\x84\xe1\x9e\x80", 2);
    // မင်္ဂလာပါ = မင်္ဂလာ|ပါ, Burmese line break.
    breaks(DROPPED, "line my (burmesedict)", UBRK_LINE, "my", "\xe1\x80\x99\xe1\x80\x84\xe1\x80\xba\xe1\x80\xb9\xe1\x80\x82\xe1\x80\x9c\xe1\x80\xac\xe1\x80\x95\xe1\x80\xab", 2);

    // Normalization and IDNA.
    normalize(KEPT, "NFC", unorm2_getNFCInstance, "e\xcc\x81", "\xc3\xa9");
    normalize(KEPT, "NFD", unorm2_getNFDInstance, "\xc3\xa9", "e\xcc\x81");
    normalize(KEPT, "NFKC", unorm2_getNFKCInstance, "\xef\xbd\xb1\xe2\x91\xa0", "\xe3\x82\xa2" "1");
    normalize(KEPT, "NFKD", unorm2_getNFKDInstance, "\xef\xac\x81", "fi");
    normalize(DROPPED, "NFKC_Casefold", unorm2_getNFKCCasefoldInstance, "\xef\xbc\xa1\xc3\x9f", "ass");
    idna(KEPT, "b\xc3\xbc" "cher.example", "xn--bcher-kva.example");
    idna(KEPT, "\xe4\xbe\x8b\xe3\x81\x88.\xe3\x83\x86\xe3\x82\xb9\xe3\x83\x88", "xn--r8jz45g.xn--zckzah");
    idna(KEPT, "\xef\xbc\xa7\xef\xbd\x8f\xef\xbd\x8f\xef\xbd\x87\xef\xbd\x8c\xef\xbd\x85.com", "google.com");

    // Collation. zh keeps pinyin and stroke (zh_Hant's default); zhuyin, unihan, big5han,
    // gb2312han and ko searchjl go.
    collation(KEPT, "en", "apple", "Banana", UCOL_LESS);
    collation(KEPT, "de", "\xc3\xa4pfel", "zebra", UCOL_LESS);
    collation(KEPT, "es", "\xc3\xb1" "a", "oa", UCOL_LESS);
    // 阿 (a) < 爸 (ba) in pinyin; in stroke order 爸 (8) > 阿 (7)... 阿 is 7 strokes, 爸 8.
    collation(KEPT, "zh", "\xe9\x98\xbf", "\xe7\x88\xb8", UCOL_LESS);
    collation(KEPT, "zh@collation=stroke", "\xe4\xb8\x80", "\xe9\x98\xbf", UCOL_LESS);
    collation(KEPT, "zh_Hant_TW", "\xe4\xb8\x80", "\xe9\x98\xbf", UCOL_LESS);
    collation(KEPT, "ja", "\xe3\x81\x82", "\xe3\x82\xa4", UCOL_LESS);
    collation(KEPT, "ko", "\xea\xb0\x80", "\xeb\x82\x98", UCOL_LESS);
    collation(KEPT, "ru", "\xd1\x91\xd0\xb6", "\xd0\xb6", UCOL_LESS);
    collation(KEPT, "und@collation=search", "a", "A", UCOL_LESS);
    {
        // Find in page: usearch with "<locale>@collation=search", the locale being "C" here.
        UErrorCode e = U_ZERO_ERROR;
        auto pattern = u16("resume");
        auto text = u16("My R\xc3\xa9sum\xc3\xa9 page");
        UStringSearch* search = usearch_open(pattern.data(), -1, text.data(), -1, "C@collation=search", nullptr, &e);
        if (U_SUCCESS(e))
            ucol_setStrength(usearch_getCollator(search), UCOL_PRIMARY);
        int32_t at = U_SUCCESS(e) ? usearch_first(search, &e) : -1;
        if (search)
            usearch_close(search);
        report("usearch", KEPT, "find resume in Resume", U_SUCCESS(e) && at == 3, std::to_string(at) + " " + u_errorName(e));
    }
    // Swedish sorts ö after z; the root order puts it with o.
    collation(DROPPED, "sv", "\xc3\xb6", "z", UCOL_GREATER);
    // Danish sorts aa after z.
    collation(DROPPED, "da", "aa", "z", UCOL_GREATER);
    // Turkish sorts ç after c+anything; root puts ç with c.
    collation(DROPPED, "tr", "\xc3\xa7" "a", "cz", UCOL_GREATER);
    // zhuyin: ㄅ-order puts 八 (ba) before 阿 (a).
    collation(DROPPED, "zh@collation=zhuyin", "\xe5\x85\xab", "\xe9\x98\xbf", UCOL_LESS);

    // Locale data: dates, numbers, plurals, relative time, lists, display names, currencies,
    // zones, for the kept languages and a few dropped ones.
    dateFormat(KEPT, "en_US", "yMMMMdjm", "September 29, 2026, 12:34 PM");
    dateFormat(KEPT, "en_GB", "yMMMMd", "29 September 2026");
    dateFormat(KEPT, "ja_JP", "yMMMMEd", "2026\xe5\xb9\xb4" "9\xe6\x9c\x88" "29\xe6\x97\xa5(\xe7\x81\xab)");
    dateFormat(KEPT, "ja_JP@calendar=japanese", "GyMMMd", "\xe4\xbb\xa4\xe5\x92\x8c" "8\xe5\xb9\xb4" "9\xe6\x9c\x88" "29\xe6\x97\xa5");
    dateFormat(KEPT, "fr_FR", "yMMMMEEEEd", "mardi 29 septembre 2026");
    dateFormat(KEPT, "de_DE", "yMMMMd", "29. September 2026");
    dateFormat(KEPT, "es_MX", "yMMMMd", "29 de septiembre de 2026");
    dateFormat(KEPT, "it_IT", "yMMMMd", "29 settembre 2026");
    dateFormat(KEPT, "nl_NL", "yMMMMd", "29 september 2026");
    dateFormat(KEPT, "pt_BR", "yMMMMd", "29 de setembro de 2026");
    dateFormat(KEPT, "ru_RU", "yMMMMd", "29 \xd1\x81\xd0\xb5\xd0\xbd\xd1\x82\xd1\x8f\xd0\xb1\xd1\x80\xd1\x8f 2026 \xd0\xb3.");
    dateFormat(KEPT, "zh_CN", "yMMMMd", "2026\xe5\xb9\xb4" "9\xe6\x9c\x88" "29\xe6\x97\xa5");
    dateFormat(KEPT, "zh_Hant_TW", "yMMMMd", "2026\xe5\xb9\xb4" "9\xe6\x9c\x88" "29\xe6\x97\xa5");
    dateFormat(KEPT, "ko_KR", "yMMMMd", "2026\xeb\x85\x84 9\xec\x9b\x94 29\xec\x9d\xbc");
    dateFormat(KEPT, "en_US", "jmz", "8:34 AM EDT", "America/New_York");
    dateFormat(DROPPED, "ar_EG", "yMMMMd", "\xd9\xa2\xd9\xa9 \xd8\xb3\xd8\xa8\xd8\xaa\xd9\x85\xd8\xa8\xd8\xb1 \xd9\xa2\xd9\xa0\xd9\xa2\xd9\xa6");
    dateFormat(DROPPED, "th_TH", "yMMMMd", "29 \xe0\xb8\x81\xe0\xb8\xb1\xe0\xb8\x99\xe0\xb8\xa2\xe0\xb8\xb2\xe0\xb8\xa2\xe0\xb8\x99 2569");
    dateFormat(DROPPED, "pl_PL", "yMMMMd", "29 wrze\xc5\x9bnia 2026");
    dateFormat(DROPPED, "sv_SE", "yMMMMd", "29 september 2026");

    numberFormat(KEPT, "en_US", "currency/USD", 1234.5, "$1,234.50");
    numberFormat(KEPT, "de_DE", "currency/EUR", 1234.5, "1.234,50\xc2\xa0\xe2\x82\xac");
    numberFormat(KEPT, "fr_FR", "percent scale/100", 0.25, "25\xc2\xa0%");
    numberFormat(KEPT, "ja_JP", "currency/JPY", 1234, "\xef\xbf\xa5" "1,234");
    numberFormat(KEPT, "en_US", "compact-short", 1234567, "1.2M");
    numberFormat(KEPT, "ja_JP", "compact-short", 12345678, "1235\xe4\xb8\x87");
    numberFormat(KEPT, "en_US", "measure-unit/length-kilometer unit-width-full-name", 3, "3 kilometers");
    numberFormat(KEPT, "de_DE", "measure-unit/duration-hour unit-width-full-name", 2, "2 Stunden");
    numberFormat(KEPT, "en_US", "numbering-system/arab", 42, "\xd9\xa4\xd9\xa2");
    numberFormat(KEPT, "zh_CN", "numbering-system/hanidec", 42, "\xe5\x9b\x9b\xe4\xba\x8c");
    numberFormat(DROPPED, "hi_IN", "group-auto", 1234567, "12,34,567");
    numberFormat(DROPPED, "pl_PL", "currency/PLN", 5, "5,00\xc2\xa0z\xc5\x82");

    {
        UErrorCode e = U_ZERO_ERROR;
        UNumberFormat* f = unum_open(UNUM_SPELLOUT, nullptr, 0, "en", nullptr, &e);
        UChar out[64];
        int32_t len = U_SUCCESS(e) ? unum_formatDouble(f, 42, out, 64, nullptr, &e) : 0;
        if (f)
            unum_close(f);
        std::string s = U_SUCCESS(e) ? utf8(out, len) : u_errorName(e);
        report("rbnf", KEPT, "en spellout", s == "forty-two", s);
    }
    {
        // 2019-05-01, Reiwa 1, written 元年 through the jpanyear numbering system (RBNF).
        UErrorCode e = U_ZERO_ERROR;
        std::string s = formatDate("ja_JP@calendar=japanese", "GyMMMd", 1556668800000.0, e);
        report("rbnf", KEPT, "ja japanese calendar year 1", s == "\xe4\xbb\xa4\xe5\x92\x8c\xe5\x85\x83\xe5\xb9\xb4" "5\xe6\x9c\x88" "1\xe6\x97\xa5", U_SUCCESS(e) ? s : u_errorName(e));
    }

    plural(KEPT, "en", 1, "one");
    plural(KEPT, "ru", 3, "few");
    plural(KEPT, "fr", 0, "one");
    plural(KEPT, "ar", 3, "few");
    plural(KEPT, "pl", 5, "many");

    relativeTime(KEPT, "en", -3, UDAT_REL_UNIT_DAY, "3 days ago");
    relativeTime(KEPT, "ja", 2, UDAT_REL_UNIT_HOUR, "2 \xe6\x99\x82\xe9\x96\x93\xe5\xbe\x8c");
    relativeTime(KEPT, "es", -1, UDAT_REL_UNIT_MINUTE, "hace 1 minuto");
    relativeTime(DROPPED, "pl", -3, UDAT_REL_UNIT_DAY, "3 dni temu");

    listFormat(KEPT, "en", "A, B, and C");
    listFormat(KEPT, "de", "A, B und C");
    listFormat(KEPT, "ja", "A\xe3\x80\x81" "B\xe3\x80\x81" "C");
    listFormat(DROPPED, "pl", "A, B i C");

    displayName(KEPT, "en", "language", "ja", "Japanese");
    displayName(KEPT, "ja", "language", "en", "\xe8\x8b\xb1\xe8\xaa\x9e");
    displayName(KEPT, "fr", "region", "DE", "Allemagne");
    displayName(KEPT, "en", "script", "Hant", "Traditional");
    displayName(DROPPED, "pl", "language", "en", "angielski");

    currencyName(KEPT, "en", "EUR", "Euro");
    currencyName(KEPT, "ja", "USD", "\xe7\xb1\xb3\xe3\x83\x89\xe3\x83\xab");
    currencyName(DROPPED, "pl", "EUR", "euro");

    zoneName(KEPT, "en", "America/Los_Angeles", "Pacific Standard Time");
    zoneName(KEPT, "ja", "Asia/Tokyo", "\xe6\x97\xa5\xe6\x9c\xac\xe6\xa8\x99\xe6\xba\x96\xe6\x99\x82");
    zoneName(KEPT, "de", "Europe/Berlin", "Mitteleurop\xc3\xa4ische Normalzeit");
    zoneName(DROPPED, "pl", "Europe/Warsaw", "czas \xc5\x9brodkowoeuropejski standardowy");

    {
        UErrorCode e = U_ZERO_ERROR;
        UEnumeration* zones = ucal_openTimeZones(&e);
        int32_t count = uenum_count(zones, &e);
        uenum_close(zones);
        report("ucal", KEPT, "ucal_openTimeZones", U_SUCCESS(e) && count > 400, std::to_string(count) + " zones");
        e = U_ZERO_ERROR;
        UChar out[64];
        int32_t len = ucal_getCanonicalTimeZoneID(u16("US/Pacific").data(), -1, out, 64, nullptr, &e);
        report("ucal", KEPT, "canonical US/Pacific", U_SUCCESS(e) && utf8(out, len) == "America/Los_Angeles", utf8(out, len));
        e = U_ZERO_ERROR;
        UCalendar* cal = ucal_open(u16("Asia/Tokyo").data(), -1, "en", UCAL_GREGORIAN, &e);
        int32_t offset = U_SUCCESS(e) ? ucal_get(cal, UCAL_ZONE_OFFSET, &e) : 0;
        if (cal)
            ucal_close(cal);
        report("ucal", KEPT, "Asia/Tokyo offset", U_SUCCESS(e) && offset == 9 * 3600000, std::to_string(offset / 3600000) + " h");
    }

    {
        UErrorCode e = U_ZERO_ERROR;
        UDateIntervalFormat* f = udtitvfmt_open("en_US", u16("MMMd").data(), -1, u16("UTC").data(), -1, &e);
        UChar out[128];
        int32_t len = U_SUCCESS(e) ? udtitvfmt_format(f, 1790685296000.0, 1790685296000.0 + 3 * 86400000.0, out, 128, nullptr, &e) : 0;
        if (f)
            udtitvfmt_close(f);
        std::string s = U_SUCCESS(e) ? utf8(out, len) : u_errorName(e);
        report("udtitv", KEPT, "en_US MMMd range", s == "Sep 29 \xe2\x80\x93 Oct 2", s);
    }

    {
        UErrorCode e = U_ZERO_ERROR;
        char buffer[64];
        uloc_addLikelySubtags("zh_TW", buffer, 64, &e);
        report("uloc", KEPT, "likely zh_TW", U_SUCCESS(e) && !strcmp(buffer, "zh_Hant_TW"), buffer);
        e = U_ZERO_ERROR;
        uloc_minimizeSubtags("ja_Jpan_JP", buffer, 64, &e);
        report("uloc", KEPT, "minimize ja_Jpan_JP", U_SUCCESS(e) && !strcmp(buffer, "ja"), buffer);
        e = U_ZERO_ERROR;
        uloc_forLanguageTag("en-US-u-ca-buddhist-nu-thai", buffer, 64, nullptr, &e);
        report("uloc", KEPT, "forLanguageTag", U_SUCCESS(e) && !strcmp(buffer, "en_US@calendar=buddhist;numbers=thai"), buffer);
        int32_t n = uloc_countAvailable();
        report("uloc", KEPT, "uloc_countAvailable", n > 50, std::to_string(n));
    }

    // Core Unicode properties, compiled into libicuuc or in small data items that stay.
    {
        report("uchar", KEPT, "u_charType Han", u_charType(0x65E5) == U_OTHER_LETTER, "");
        report("uchar", KEPT, "emoji property", u_hasBinaryProperty(0x1F44D, UCHAR_EMOJI_PRESENTATION), "uemoji.icu");
        report("uchar", KEPT, "extended pictographic", u_hasBinaryProperty(0x1F600, UCHAR_EXTENDED_PICTOGRAPHIC), "");
        UErrorCode e = U_ZERO_ERROR;
        report("uscript", KEPT, "uscript_getScript", uscript_getScript(0x3042, &e) == USCRIPT_HIRAGANA, "");
        report("uchar", KEPT, "u_getIntPropertyValue ea", u_getIntPropertyValue(0x3042, UCHAR_EAST_ASIAN_WIDTH) == U_EA_WIDE, "");
        report("uchar", KEPT, "InPC (ulayout)", u_getIntPropertyValue(0x0947, UCHAR_INDIC_POSITIONAL_CATEGORY) != 0, "ulayout.icu");
        report("ubidi", KEPT, "bidi class", u_charDirection(0x05D0) == U_RIGHT_TO_LEFT, "");
        UChar upper[16];
        e = U_ZERO_ERROR;
        int32_t len = u_strToUpper(upper, 16, u16("i").data(), -1, "tr", &e);
        report("ucase", KEPT, "tr upper i", U_SUCCESS(e) && utf8(upper, len) == "\xc4\xb0", utf8(upper, len));
        e = U_ZERO_ERROR;
        UChar32 c = u_charFromName(U_UNICODE_CHAR_NAME, "LATIN SMALL LETTER A", &e);
        report("unames", DROPPED, "u_charFromName", U_SUCCESS(e) && c == 'a', u_errorName(e));
        e = U_ZERO_ERROR;
        USpoofChecker* sc = uspoof_open(&e);
        int32_t result = U_SUCCESS(e) ? uspoof_areConfusableUTF8(sc, "paypal", -1, "p\xd0\xb0ypal", -1, &e) : 0;
        if (sc)
            uspoof_close(sc);
        report("uspoof", DROPPED, "confusable paypal", U_SUCCESS(e) && result, u_errorName(e));
        e = U_ZERO_ERROR;
        UCharsetDetector* csd = ucsdet_open(&e);
        const char* text = "\x93\xfa\x96\x7b\x8c\xea\x82\xcc\x95\xb6\x8f\xcd\x82\xc5\x82\xb7\x81\x42\x93\xfa\x96\x7b\x8c\xea\x82\xcc\x95\xb6\x8f\xcd\x82\xc5\x82\xb7\x81\x42";
        ucsdet_setText(csd, text, strlen(text), &e);
        const UCharsetMatch* m = ucsdet_detect(csd, &e);
        const char* name = m ? ucsdet_getName(m, &e) : "none";
        report("ucsdet", KEPT, "detect Shift_JIS", U_SUCCESS(e) && !strcmp(name, "Shift_JIS"), name);
        ucsdet_close(csd);
    }

    printf("\nkept checks passed: %d, failed: %d; dropped checks lost: %d, still working: %d\n",
        keptPassed, failures, droppedFailed, droppedWorked);
    return failures ? 1 : 0;
}
