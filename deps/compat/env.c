/*
 * The env.txt reader every app shares. A line is NAME=VALUE, a " #" after the value starts a
 * comment, blank lines and lines starting with # are skipped, and a line over ENV_LINE_MAX bytes is
 * skipped whole. Each line is set in the environment and logged; a name that nothing reads (not
 * in envnames.h, which check-env-docs.py generates from the sources and the READMEs) is logged as a
 * warning with the nearest name that is read, and the last line says how many lines there were,
 * how many names were unknown and how many set a switch to the value it has anyway.
 *
 * Builds on the Mac too, for the test in compat/test.
 */

#include "wiiucompat.h"

#include "envnames.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ENV_LINE_MAX 1024
#define ENV_FILE_MAX (256 * 1024)
#define NAMES (sizeof(envNames) / sizeof(envNames[0]))

static const struct EnvName* findName(const char* name)
{
    size_t low = 0, high = NAMES;
    while (low < high) {
        size_t middle = (low + high) / 2;
        int order = strcmp(name, envNames[middle].name);
        if (!order)
            return &envNames[middle];
        if (order < 0)
            high = middle;
        else
            low = middle + 1;
    }
    return NULL;
}

// JavaScriptCore's options and the per-thread placement pairs are named from a table at run time.
static int hasKnownPrefix(const char* name)
{
    return !strncmp(name, "JSC_", 4) || !strncmp(name, "THREAD_CORE_", 12) || !strncmp(name, "THREAD_PRIORITY_", 16);
}

int wiiu_env_known(const char* name)
{
    return findName(name) || hasKnownPrefix(name);
}

// Edit distance, or 3 when it's more than 2.
static int distance(const char* a, const char* b)
{
    size_t la = strlen(a), lb = strlen(b);
    if (la > 63 || lb > 63 || (la > lb ? la - lb : lb - la) > 2)
        return 3;
    int row[64];
    for (size_t j = 0; j <= lb; ++j)
        row[j] = (int)j;
    for (size_t i = 1; i <= la; ++i) {
        int diagonal = row[0];
        row[0] = (int)i;
        for (size_t j = 1; j <= lb; ++j) {
            int up = row[j];
            int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            int best = diagonal + cost;
            if (row[j] + 1 < best)
                best = row[j] + 1;
            if (row[j - 1] + 1 < best)
                best = row[j - 1] + 1;
            row[j] = best;
            diagonal = up;
        }
    }
    return row[lb] > 2 ? 3 : row[lb];
}

static const char* nearest(const char* name)
{
    const char* best = NULL;
    int bestDistance = 3;
    for (size_t i = 0; i < NAMES; ++i) {
        int d = distance(name, envNames[i].name);
        if (d < bestDistance) {
            bestDistance = d;
            best = envNames[i].name;
        }
    }
    return best;
}

// A name with one of these in it, in any case, logs its value's length in place of the value, and
// so does a value over 32 characters, so a credential put in env.txt never reaches log.txt.
static int isSecret(const char* name, const char* value)
{
    static const char* const words[] = { "KEY", "TOKEN", "SECRET", "PASS", "COOKIE", "AUTH", "CRED", "SESSION", "SIGN" };
    char upper[ENV_LINE_MAX];
    size_t length = 0;
    for (; name[length] && length < sizeof(upper) - 1; ++length)
        upper[length] = (char)toupper((unsigned char)name[length]);
    upper[length] = 0;
    if (strlen(value) > 32)
        return 1;
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i) {
        if (strstr(upper, words[i]))
            return 1;
    }
    return 0;
}

// Where the user:password@ part of a URL-shaped value (scheme optional) ends, 0 if it has none; *start gets where it begins.
// It ends at the last @ in the value, since a password can hold an unencoded / ? or #, so an @ in a path
// hides the host too.
static size_t userinfoEnd(const char* value, size_t* start)
{
    const char* scheme = strstr(value, "://");
    const char* authority = scheme ? scheme + 3 : value;
    const char* at = strrchr(authority, '@');
    if (!at)
        return 0;
    *start = (size_t)(authority - value);
    return (size_t)(at + 1 - value);
}

int wiiu_env_logged(const char* name, const char* value, char* out, size_t size)
{
    if (isSecret(name, value))
        return snprintf(out, size, "%s=<%u chars>", name, (unsigned)strlen(value));
    // A proxy URL's user and password are left out whole, whatever their length.
    size_t start = 0;
    size_t end = userinfoEnd(value, &start);
    if (end)
        return snprintf(out, size, "%s=%.*s<hidden>@%s", name, (int)start, value, value + end);
    return snprintf(out, size, "%s=%s", name, value);
}

static char* trimmed(char* text)
{
    while (*text == ' ' || *text == '\t')
        ++text;
    char* end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        *--end = 0;
    return text;
}

int wiiu_env_apply(const char* text, size_t length)
{
    unsigned lines = 0, unknown = 0, same = 0, applied = 0;
    size_t at = 0;
    unsigned number = 0;
    char line[ENV_LINE_MAX];
    while (at < length) {
        const char* newline = memchr(text + at, '\n', length - at);
        size_t end = newline ? (size_t)(newline - text) : length;
        size_t size = end - at;
        const char* start = text + at;
        at = end + 1;
        ++number;
        if (size >= ENV_LINE_MAX) {
            ++lines;
            wiiu_diag_line(WIIU_LOG_WARN, "env: line %u is %u bytes, over the %d the reader takes, so it's skipped", number,
                (unsigned)size, ENV_LINE_MAX - 1);
            continue;
        }
        memcpy(line, start, size);
        line[size] = 0;
        char* content = trimmed(line);
        char* equals = strchr(content, '=');
        if (!*content || *content == '#' || !equals)
            continue;
        *equals = 0;
        char* name = trimmed(content);
        char* value = equals + 1;
        // A # after a space or tab starts a comment; one at the very start of the value doesn't.
        for (char* c = *value ? value + 1 : value; *c; ++c) {
            if (*c == '#' && (c[-1] == ' ' || c[-1] == '\t')) {
                *c = 0;
                break;
            }
        }
        value = trimmed(value);
        if (!*name)
            continue;
        ++lines;
        ++applied;
        setenv(name, value, 1);
        char shown[ENV_LINE_MAX + 16];
        wiiu_env_logged(name, value, shown, sizeof(shown));
        wiiu_diag_line(wiiu_diag_level() == WIIU_LOG_WARN ? WIIU_LOG_WARN : WIIU_LOG_INFO, "%s", shown);
        const struct EnvName* known = findName(name);
        if (!known && !hasKnownPrefix(name)) {
            ++unknown;
            const char* close = nearest(name);
            if (close)
                wiiu_diag_line(WIIU_LOG_WARN, "env: %s isn't read anywhere, did you mean %s?", name, close);
            else
                wiiu_diag_line(WIIU_LOG_WARN, "env: %s isn't read anywhere", name);
        } else if (known && known->value && !strcmp(known->value, value))
            ++same;
    }
    wiiu_diag_line(wiiu_diag_level() == WIIU_LOG_WARN ? WIIU_LOG_WARN : WIIU_LOG_INFO,
        "env: %u lines, %u unknown, %u equal to the default", lines, unknown, same);
    wiiu_diag_apply_env();
    return (int)applied;
}

int wiiu_env_read(const char* path)
{
    FILE* file = fopen(path, "rb");
    if (!file)
        return -1;
    char* text = malloc(ENV_FILE_MAX + 1);
    if (!text) {
        fclose(file);
        return -1;
    }
    size_t length = fread(text, 1, ENV_FILE_MAX, file);
    fclose(file);
    int applied = wiiu_env_apply(text, length);
    free(text);
    return applied;
}
