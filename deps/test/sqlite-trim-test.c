// Runs each SQLite call the engine and libwiiucompat make against an amalgamation built with
// deps/build.sh's flags and sqlite-cuts.txt, so a cut that takes away something in use fails here
// at link or run time. Exits nonzero on the first failure.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sqlite3.h"

static int failures;

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "sqlite-trim-test: line %d: %s\n", __LINE__, #condition); \
        failures++; \
    } \
} while (0)

static int authorized;

static int authorize(void* user, int action, const char* a, const char* b, const char* c, const char* d)
{
    (void)user;
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    if (action == SQLITE_INSERT)
        authorized++;
    return SQLITE_OK;
}

static int reverse(void* user, int lengthA, const void* a, int lengthB, const void* b)
{
    (void)user;
    int length = lengthA < lengthB ? lengthA : lengthB;
    int order = memcmp(a, b, length);
    return order ? -order : lengthB - lengthA;
}

static void twice(sqlite3_context* context, int count, sqlite3_value** values)
{
    CHECK(count == 1);
    CHECK(sqlite3_user_data(context) == (void*)&failures);
    if (sqlite3_value_type(values[0]) != SQLITE_INTEGER) {
        sqlite3_result_error(context, "not an integer", -1);
        return;
    }
    CHECK(sqlite3_value_bytes(values[0]) > 0);
    CHECK(sqlite3_value_text(values[0]) != NULL);
    sqlite3_result_double(context, sqlite3_value_double(values[0]) * 2);
}

static int busy(void* user, int count)
{
    (void)user;
    (void)count;
    return 0;
}

static int walHook(void* user, sqlite3* db, const char* name, int pages)
{
    (void)user;
    (void)db;
    (void)name;
    (void)pages;
    return SQLITE_OK;
}

int main(void)
{
    CHECK(sqlite3_initialize() == SQLITE_OK);
    CHECK(sqlite3_vfs_find(NULL) != NULL);
    sqlite3_vfs* vfs = sqlite3_vfs_find(NULL);
    CHECK(sqlite3_vfs_register(vfs, 1) == SQLITE_OK);

    sqlite3* db = NULL;
    CHECK(sqlite3_open_v2(":memory:", &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) == SQLITE_OK);
    CHECK(sqlite3_extended_result_codes(db, 1) == SQLITE_OK);
    CHECK(sqlite3_busy_timeout(db, 100) == SQLITE_OK);
    CHECK(sqlite3_busy_handler(db, busy, NULL) == SQLITE_OK);
    sqlite3_wal_hook(db, walHook, NULL);
    CHECK(sqlite3_set_authorizer(db, authorize, NULL) == SQLITE_OK);
    CHECK(sqlite3_create_collation_v2(db, "REVERSE", SQLITE_UTF8, NULL, reverse, NULL) == SQLITE_OK);
    CHECK(sqlite3_create_function(db, "twice", 1, SQLITE_UTF8, &failures, twice, NULL, NULL) == SQLITE_OK);

    CHECK(sqlite3_exec(db, "CREATE TABLE t (k TEXT COLLATE REVERSE, n INTEGER, d REAL, b BLOB)", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(sqlite3_get_autocommit(db));
    CHECK(sqlite3_exec(db, "BEGIN", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(!sqlite3_get_autocommit(db));

    sqlite3_stmt* insert = NULL;
    CHECK(sqlite3_prepare_v2(db, "INSERT INTO t VALUES (?, ?, ?, ?)", -1, &insert, NULL) == SQLITE_OK);
    CHECK(sqlite3_bind_parameter_count(insert) == 4);
    CHECK(!sqlite3_stmt_readonly(insert));
    const char* keys[] = { "apple", "banana", "cherry" };
    for (int i = 0; i < 3; i++) {
        CHECK(sqlite3_bind_text(insert, 1, keys[i], -1, SQLITE_TRANSIENT) == SQLITE_OK);
        CHECK(sqlite3_bind_int(insert, 2, i) == SQLITE_OK);
        CHECK(sqlite3_bind_double(insert, 3, i + 0.5) == SQLITE_OK);
        if (i == 2)
            CHECK(sqlite3_bind_null(insert, 4) == SQLITE_OK);
        else
            CHECK(sqlite3_bind_blob64(insert, 4, keys[i], strlen(keys[i]), SQLITE_TRANSIENT) == SQLITE_OK);
        CHECK(sqlite3_step(insert) == SQLITE_DONE);
        CHECK(sqlite3_changes(db) == 1);
        CHECK(sqlite3_last_insert_rowid(db) == i + 1);
        CHECK(sqlite3_reset(insert) == SQLITE_OK);
        CHECK(sqlite3_clear_bindings(insert) == SQLITE_OK);
    }
    CHECK(sqlite3_finalize(insert) == SQLITE_OK);
    CHECK(authorized > 0);
    CHECK(sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK);

    sqlite3_stmt* select = NULL;
    CHECK(sqlite3_prepare_v2(db, "SELECT k, n, twice(n), d, b FROM t ORDER BY k", -1, &select, NULL) == SQLITE_OK);
    CHECK(sqlite3_stmt_readonly(select));
    CHECK(!strcmp(sqlite3_column_decltype(select, 0), "TEXT"));
    CHECK(!strcmp(sqlite3_column_name(select, 2), "twice(n)"));
    CHECK(sqlite3_step(select) == SQLITE_ROW);
    CHECK(sqlite3_stmt_busy(select));
    CHECK(sqlite3_data_count(select) == 5);
    // REVERSE puts cherry first.
    CHECK(!strcmp((const char*)sqlite3_column_text(select, 0), "cherry"));
    CHECK(sqlite3_column_int(select, 1) == 2);
    CHECK(sqlite3_column_int64(select, 1) == 2);
    CHECK(sqlite3_column_double(select, 2) == 4.0);
    CHECK(sqlite3_column_double(select, 3) == 2.5);
    CHECK(sqlite3_column_blob(select, 4) == NULL);
    CHECK(sqlite3_column_bytes(select, 4) == 0);
    CHECK(sqlite3_column_value(select, 0) != NULL);
    CHECK(sqlite3_step(select) == SQLITE_ROW);
    CHECK(sqlite3_column_bytes(select, 4) == 6);
    CHECK(!memcmp(sqlite3_column_blob(select, 4), "banana", 6));
    CHECK(sqlite3_finalize(select) == SQLITE_OK);

    sqlite3_stmt* copy = NULL;
    CHECK(sqlite3_prepare_v2(db, "SELECT ?", -1, &copy, NULL) == SQLITE_OK);
    sqlite3_stmt* source = NULL;
    CHECK(sqlite3_prepare_v2(db, "SELECT n FROM t WHERE k = 'apple'", -1, &source, NULL) == SQLITE_OK);
    CHECK(sqlite3_step(source) == SQLITE_ROW);
    CHECK(sqlite3_bind_value(copy, 1, sqlite3_column_value(source, 0)) == SQLITE_OK);
    CHECK(sqlite3_step(copy) == SQLITE_ROW);
    CHECK(sqlite3_column_int(copy, 0) == 0);
    sqlite3_finalize(copy);
    sqlite3_finalize(source);

    CHECK(sqlite3_exec(db, "SELECT twice('x')", NULL, NULL, NULL) == SQLITE_ERROR);
    CHECK(!strcmp(sqlite3_errmsg(db), "not an integer"));
    CHECK(sqlite3_errcode(db) == SQLITE_ERROR);
    CHECK(!strcmp(sqlite3_errstr(SQLITE_BUSY), "database is locked"));

    int logged = -1, checkpointed = -1;
    CHECK(sqlite3_wal_checkpoint_v2(db, NULL, SQLITE_CHECKPOINT_PASSIVE, &logged, &checkpointed) == SQLITE_OK);
    CHECK(sqlite3_db_release_memory(db) == SQLITE_OK);
    sqlite3_interrupt(db);

    sqlite3_int64 size = 0;
    unsigned char* image = sqlite3_serialize(db, "main", &size, 0);
    CHECK(image && size > 0);
    sqlite3* restored = NULL;
    CHECK(sqlite3_open(":memory:", &restored) == SQLITE_OK);
    unsigned char* copyImage = sqlite3_malloc64(size);
    CHECK(copyImage != NULL);
    memcpy(copyImage, image, size);
    sqlite3_free(image);
    CHECK(sqlite3_deserialize(restored, "main", copyImage, size, size,
        SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE) == SQLITE_OK);
    // The collation is the original connection's; the copy only needs to read its rows.
    CHECK(sqlite3_create_collation_v2(restored, "REVERSE", SQLITE_UTF8, NULL, reverse, NULL) == SQLITE_OK);
    sqlite3_stmt* count = NULL;
    CHECK(sqlite3_prepare_v2(restored, "SELECT count(*) FROM t", -1, &count, NULL) == SQLITE_OK);
    CHECK(sqlite3_step(count) == SQLITE_ROW);
    CHECK(sqlite3_column_int(count, 0) == 3);
    sqlite3_finalize(count);
    CHECK(sqlite3_close(restored) == SQLITE_OK);

    // What the cuts took away is gone: json() is no function.
    CHECK(sqlite3_exec(db, "SELECT json('{}')", NULL, NULL, NULL) == SQLITE_ERROR);
    CHECK(sqlite3_close_v2(db) == SQLITE_OK);

    if (failures) {
        fprintf(stderr, "sqlite-trim-test: %d failed\n", failures);
        return 1;
    }
    printf("sqlite-trim-test: all calls pass\n");
    return 0;
}
