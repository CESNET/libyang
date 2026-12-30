/**
 * @file test_cbor.c
 * @author Juraj Budai <budai@cesnet.cz>
 * @author Michal Vasko <mvasko@cesnet.cz>
 * @brief Cmocka tests for CBOR data format.
 *
 * Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * This source code is licensed under BSD 3-Clause License (the "License").
 * You may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     https://opensource.org/licenses/BSD-3-Clause
 */
#define _UTEST_MAIN_
#include "utests.h"

#include <cbor.h>

#include "in_internal.h"
#include "parser_data.h"
#include "printer_data.h"

void **glob_state;

static int
setup(void **state)
{
    UTEST_SETUP;
    glob_state = state;

    assert_int_equal(LY_SUCCESS, ly_ctx_set_searchdir(UTEST_LYCTX, TESTS_DIR_MODULES_YANG));
    assert_non_null(ly_ctx_load_module(UTEST_LYCTX, "cbor-test", NULL, NULL));

    return 0;
}

struct test_case {
    const char *name;
    const char *json;
};

static void
test_node(void **state)
{
    struct lyd_node *tree;
    char *buffer, *json;
    struct ly_out *out;
    size_t i;
    uint32_t parse_opts;

    const struct test_case tests[] = {
        {"lf-str",      "{\"cbor-test:lf-str\":\"example string\"}"},
        {"lf-bool",     "{\"cbor-test:lf-bool\":true}"},
        {"lf-empty",    "{\"cbor-test:lf-empty\":[null]}"},
        {"lf-bin",      "{\"cbor-test:lf-bin\":\"dGVzdA==\"}"},
        {"lf-dec64",    "{\"cbor-test:lf-dec64\":\"12.34\"}"},

        {"lf-intg8",    "{\"cbor-test:lf-intg8\":-128}"},
        {"lf-intg16",   "{\"cbor-test:lf-intg16\":-32768}"},
        {"lf-intg32",   "{\"cbor-test:lf-intg32\":-2147483648}"},
        {"lf-intg64",   "{\"cbor-test:lf-intg64\":\"-9223372036854775808\"}"},

        {"lf-uintg8",   "{\"cbor-test:lf-uintg8\":255}"},
        {"lf-uintg16",  "{\"cbor-test:lf-uintg16\":65535}"},
        {"lf-uintg32",  "{\"cbor-test:lf-uintg32\":4294967295}"},
        {"lf-uintg64",  "{\"cbor-test:lf-uintg64\":\"18446744073709551615\"}"},

        {"lf-enum",     "{\"cbor-test:lf-enum\":\"green\"}"},
        {"lf-bits",     "{\"cbor-test:lf-bits\":\"up running\"}"},
        {"lf-idenref",  "{\"cbor-test:lf-idenref\":\"ethernet\"}"},
        {
            "lf-inst-id",
            "{"
            "\"cbor-test:cont-root\":{\"lf-root-str\":\"example string\"},"
            "\"cbor-test:lf-inst-id\":\"/cbor-test:cont-root/lf-root-str\""
            "}"
        },
        {"lf-union-s",  "{\"cbor-test:lf-union\":\"text\"}"},
        {"lf-union-b",  "{\"cbor-test:lf-union\":false}"},
        {
            "lf-lfref",
            "{"
            "\"cbor-test:lf-str\":\"referenced string\","
            "\"cbor-test:lf-lfref\":\"referenced string\""
            "}"
        },
        {
            "augment",
            "{"
            "\"cbor-test:cont-root\":{"
            "\"lf-root-str\":\"example string\","
            "\"lf-augmented-str\":\"augmented string\""
            "}"
            "}"
        },
        {"anydata",  "{\"cbor-test:anydata-payload\":{\"nested-key\":\"value\"}}"},
        {"anydata-leaflist", "{\"cbor-test:anydata-payload\":{\"nested-ll\":[\"a\",\"b\",\"c\"]}}"},
        {"anydata-list", "{\"cbor-test:anydata-payload\":{\"nested-list\":[{\"k\":\"a\"},{\"k\":\"b\"}]}}"},
        {"anydata-empty", "{\"cbor-test:anydata-payload\":{\"nested-empty\":[null]}}"},
        {"anydata-strict", "{\"cbor-test:anydata-payload\":{\"list-user\":[{\"key-id\":1,\"lf-name\":\"Alice\"}]}}"},
        {"anyxml",   "{\"cbor-test:anyxml-payload\":{\"xml-element\":\"text\"}}"},
        {"ll-str",      "{\"cbor-test:ll-str\":[\"val1\",\"val2\",\"val3\",\"val4\"]}"},
        {"ll-intg32",   "{\"cbor-test:ll-intg32\":[-30,10,20]}"},
        {"list-one",    "{\"cbor-test:list-user\":[{\"key-id\":1,\"lf-name\":\"Alice\"}]}"},
        {"list-multi",  "{\"cbor-test:list-user\":[{\"key-id\":1,\"lf-name\":\"Alice\"},{\"key-id\":2,\"lf-name\":\"Bob\"}]}"},
        {"choice-tcp",   "{\"cbor-test:lf-tcp-port\":8080}"},
        {"choice-unix",  "{\"cbor-test:lf-unix-socket\":\"/var/run/test.sock\"}"},
    };

    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        if (!strcmp(tests[i].name, "anydata-strict")) {
            parse_opts = LYD_PARSE_STRICT | LYD_PARSE_ANYDATA_STRICT;
        } else {
            parse_opts = LYD_PARSE_STRICT;
        }
        CHECK_PARSE_LYD_PARAM(tests[i].json, LYD_JSON, parse_opts, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);

        assert_int_equal(LY_SUCCESS, ly_out_new_memory(&buffer, 0, &out));
        assert_int_equal(LY_SUCCESS, lyd_print_all(out, tree, LYD_CBOR, 0));

        lyd_free_all(tree);

        assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(((struct utest_context *)*state)->ctx, buffer,
                (uint32_t)ly_out_printed(out), LYD_CBOR, LYD_PARSE_ONLY, 0, &tree));

        ly_out_free(out, NULL, 0);
        free(buffer);

        assert_int_equal(LY_SUCCESS, lyd_print_mem(&json, tree, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
        assert_string_equal(json, tests[i].json);

        free(json);
        lyd_free_all(tree);
    }
}

/**
 * @brief Regression test: printing a (leaf-)list nested inside a list.
 *
 * The CBOR printer used to keep a single "currently open array" pointer in its
 * context. When a leaf-list (or list) was nested inside a list, printing the
 * inner array overwrote that pointer and then reset it to NULL, so the outer
 * list pushed into a NULL array and the printer crashed (SIGSEGV in
 * cbor_array_push()). This exercises exactly that structure and additionally
 * checks the JSON round-trip fidelity.
 */
static void
test_nested_list(void **state)
{
    struct lyd_node *tree;
    char *buffer, *json;
    struct ly_out *out;
    size_t i;

    const struct test_case tests[] = {
        /* leaf-list nested inside a list */
        {
            "ll-in-list",
            "{\"cbor-test:list-nested\":["
            "{\"id\":\"a\",\"tags\":[\"t1\",\"t2\"]}"
            "]}"
        },
        /* list nested inside a list, the inner list holding a leaf-list */
        {
            "list-in-list",
            "{\"cbor-test:list-nested\":["
            "{\"id\":\"a\",\"inner\":[{\"iid\":1,\"vals\":[10,20]},{\"iid\":2,\"vals\":[30]}]}"
            "]}"
        },
        /* several outer instances mixing nested leaf-lists and lists */
        {
            "multi-nested",
            "{\"cbor-test:list-nested\":["
            "{\"id\":\"a\",\"tags\":[\"t1\",\"t2\"],\"inner\":[{\"iid\":1,\"vals\":[10,20]}]},"
            "{\"id\":\"b\",\"inner\":[{\"iid\":3,\"vals\":[40]}]}"
            "]}"
        },
    };

    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        CHECK_PARSE_LYD_PARAM(tests[i].json, LYD_JSON, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);

        assert_int_equal(LY_SUCCESS, ly_out_new_memory(&buffer, 0, &out));
        /* this print call is what used to crash */
        assert_int_equal(LY_SUCCESS, lyd_print_all(out, tree, LYD_CBOR, 0));

        lyd_free_all(tree);

        assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(((struct utest_context *)*state)->ctx, buffer,
                (uint32_t)ly_out_printed(out), LYD_CBOR, LYD_PARSE_ONLY, 0, &tree));

        ly_out_free(out, NULL, 0);
        free(buffer);

        assert_int_equal(LY_SUCCESS, lyd_print_mem(&json, tree, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
        assert_string_equal(json, tests[i].json);

        free(json);
        lyd_free_all(tree);
    }
}

static void
test_operations(void **state)
{
    struct lyd_node *tree;
    char *buffer, *json;
    struct ly_out *out;
    struct ly_in *in;
    size_t i;

    const struct test_case tests[] = {
        {"rpc",          "{\"cbor-test:rpc-reset\":{\"lf1\":true}}"},
        {"notification", "{\"cbor-test:notif-alarm\":{\"lf-severity\":\"warning\",\"lf-message\":\"Something\"}}"},
        {"notification-nested", "{\"cbor-test:list-user\":[{\"key-id\":1,\"notif-user\":{\"lf-reason\":\"x\"}}]}"},
        {"notification-anydata", "{\"cbor-test:notif-alarm\":{\"anydata-payload\":{\"list-user\":[{\"key-id\":1}]}}}"},
    };

    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        enum lyd_type type = (strcmp(tests[i].name, "rpc") == 0) ? LYD_TYPE_RPC_YANG : LYD_TYPE_NOTIF_YANG;

        assert_int_equal(LY_SUCCESS, ly_in_new_memory(tests[i].json, &in));
        assert_int_equal(LY_SUCCESS, lyd_parse_op(((struct utest_context *)*state)->ctx, NULL, in, LYD_JSON, type, 0, &tree, NULL));
        ly_in_free(in, 0);

        assert_int_equal(LY_SUCCESS, ly_out_new_memory(&buffer, 0, &out));
        assert_int_equal(LY_SUCCESS, lyd_print_all(out, tree, LYD_CBOR, 0));

        lyd_free_all(tree);

        assert_int_equal(LY_SUCCESS, ly_in_new_memory_chunk(buffer, ly_out_printed(out), &in));
        assert_int_equal(LY_SUCCESS, lyd_parse_op(((struct utest_context *)*state)->ctx, NULL, in, LYD_CBOR, type, 0, &tree, NULL));
        ly_in_free(in, 0);

        ly_out_free(out, NULL, 0);
        free(buffer);

        assert_int_equal(LY_SUCCESS, lyd_print_mem(&json, tree, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
        assert_string_equal(json, tests[i].json);

        free(json);
        lyd_free_all(tree);
    }
}

static void
test_structure(void **state)
{
    struct lyd_node *tree;
    char *buffer, *json;
    struct ly_out *out;
    const char *mod, *data;

    mod = "module a {yang-version 1.1; namespace urn:tests:a; prefix a;"
            "import ietf-yang-structure-ext {prefix sx;}"
            "sx:structure struct {container x {leaf y {type string;} leaf z {type uint8; mandatory true;}}}}";
    UTEST_ADD_MODULE(mod, LYS_IN_YANG, NULL, NULL);

    data = "{\"a:struct\":{\"x\":{\"y\":\"val\",\"z\":25}}}";
    assert_int_equal(LY_SUCCESS, lyd_parse_data_mem(UTEST_LYCTX, data, LYD_JSON, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, &tree));
    assert_int_equal(LY_SUCCESS, ly_out_new_memory(&buffer, 0, &out));
    assert_int_equal(LY_SUCCESS, lyd_print_all(out, tree, LYD_CBOR, 0));
    lyd_free_all(tree);

    assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(UTEST_LYCTX, buffer, ly_out_printed(out), LYD_CBOR,
            LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, &tree));
    ly_out_free(out, NULL, 0);
    free(buffer);
    assert_true(tree->flags & LYD_EXT);

    assert_int_equal(LY_SUCCESS, lyd_print_mem(&json, tree, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
    assert_string_equal(json, data);
    free(json);
    lyd_free_all(tree);
}

static LY_ERR
test_ext_data_clb(const struct lysc_ext_instance *ext, const struct lyd_node *UNUSED(parent), void *user_data,
        void **ext_data, ly_bool *ext_data_free)
{
    void **state = glob_state;
    struct lyd_node *data = NULL;
    const struct lys_module *sm_mod;

    (void)ext;

    if (user_data) {
        ly_ctx_set_ext_data_clb(UTEST_LYCTX, test_ext_data_clb, NULL);
        CHECK_PARSE_LYD_PARAM(user_data, LYD_XML, LYD_PARSE_STRICT | LYD_PARSE_ONLY, 0, LY_SUCCESS, data);
        sm_mod = ly_ctx_get_module_implemented(UTEST_LYCTX, "ietf-yang-schema-mount");
        assert_int_equal(LY_SUCCESS, lyd_validate_module(&data, sm_mod, 0, NULL));
        ly_ctx_set_ext_data_clb(UTEST_LYCTX, test_ext_data_clb, user_data);
    }

    *ext_data = data;
    *ext_data_free = 1;
    return LY_SUCCESS;
}

static void
test_schema_mount(void **state)
{
    struct lyd_node *tree = NULL;
    char *cbor_buffer = NULL, *xml_buffer = NULL;
    const char *ext_data, *input_xml;
    struct ly_out *out_cbor = NULL;

    assert_non_null(ly_ctx_load_module(UTEST_LYCTX, "base-mod", NULL, NULL));

    ext_data =
            "<yang-library xmlns=\"urn:ietf:params:xml:ns:yang:ietf-yang-library\" "
            "    xmlns:ds=\"urn:ietf:params:xml:ns:yang:ietf-datastores\">"
            "  <module-set>"
            "    <name>mount-set</name>"
            "    <module>"
            "      <name>base-mod</name>"
            "      <namespace>urn:example:base-mod</namespace>"
            "    </module>"
            "  </module-set>"
            "  <schema>"
            "    <name>mount-schema</name>"
            "    <module-set>mount-set</module-set>"
            "  </schema>"
            "  <datastore>"
            "    <name>ds:running</name>"
            "    <schema>mount-schema</schema>"
            "  </datastore>"
            "  <content-id>1</content-id>"
            "</yang-library>"
            "<schema-mounts xmlns=\"urn:ietf:params:xml:ns:yang:ietf-yang-schema-mount\">"
            "  <mount-point>"
            "    <module>cbor-test</module>"
            "    <label>services</label>"
            "    <inline/>"
            "  </mount-point>"
            "</schema-mounts>";

    input_xml =
            "<cont-root xmlns=\"urn:cbor:test\">\n"
            "  <lf-root-str>Hello</lf-root-str>\n"
            "  <services>\n"
            "    <val xmlns=\"urn:example:base-mod\">Mounted value</val>\n"
            "  </services>\n"
            "</cont-root>\n";

    ly_ctx_set_ext_data_clb(UTEST_LYCTX, test_ext_data_clb, (void *)ext_data);

    CHECK_PARSE_LYD_PARAM(input_xml, LYD_XML, LYD_PARSE_STRICT | LYD_PARSE_ONLY, 0, LY_SUCCESS, tree);

    assert_int_equal(LY_SUCCESS, ly_out_new_memory(&cbor_buffer, 0, &out_cbor));
    assert_int_equal(LY_SUCCESS, lyd_print_all(out_cbor, tree, LYD_CBOR, 0));

    lyd_free_all(tree);
    tree = NULL;

    assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(UTEST_LYCTX, cbor_buffer,
            (uint32_t)ly_out_printed(out_cbor), LYD_CBOR, LYD_PARSE_STRICT | LYD_PARSE_ONLY, 0, &tree));

    ly_out_free(out_cbor, NULL, 0);
    free(cbor_buffer);

    assert_int_equal(LY_SUCCESS, lyd_print_mem(&xml_buffer, tree, LYD_XML, LYD_PRINT_SIBLINGS));
    assert_string_equal(input_xml, xml_buffer);

    free(xml_buffer);
    lyd_free_all(tree);
}

static void
test_opaque(void **state)
{
    struct lyd_node *tree;
    char *buffer, *json;
    const char *input_json;
    struct ly_out *out;

    input_json =
            "{"
            "\"cbor-test:cont-root\":{"
            "\"lf-root-str\":\"Something\","
            "\"nonexisting-element\":\"Random value\""
            "}"
            "}";

    CHECK_PARSE_LYD_PARAM(input_json, LYD_JSON, LYD_PARSE_ONLY | LYD_PARSE_OPAQ, 0, LY_SUCCESS, tree);

    assert_int_equal(LY_SUCCESS, ly_out_new_memory(&buffer, 0, &out));
    assert_int_equal(LY_SUCCESS, lyd_print_all(out, tree, LYD_CBOR, 0));

    lyd_free_all(tree);

    assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(((struct utest_context *)*state)->ctx, buffer,
            (uint32_t)ly_out_printed(out), LYD_CBOR, LYD_PARSE_ONLY | LYD_PARSE_OPAQ, 0, &tree));

    ly_out_free(out, NULL, 0);
    free(buffer);

    assert_int_equal(LY_SUCCESS, lyd_print_mem(&json, tree, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
    assert_string_equal(json, input_json);

    free(json);
    lyd_free_all(tree);
}

static void
test_opaque_list(void **state)
{
    struct lyd_node *tree;
    char *buffer, *json;
    struct ly_out *out;
    size_t i;

    /* invalid leaf-list values are stored as opaque nodes, one and more instances */
    const struct test_case tests[] = {
        {"single",   "{\"cbor-test:ll-intg32\":[\"not a number\"]}"},
        {"multiple", "{\"cbor-test:ll-intg32\":[\"x\",\"y\",\"z\"]}"},
        {"nested",   "{\"cbor-test:list-nested\":[{\"id\":\"a\",\"inner\":[{\"iid\":1,\"vals\":[\"q\"]}]}]}"},
    };

    for (i = 0; i < sizeof tests / sizeof *tests; ++i) {
        CHECK_PARSE_LYD_PARAM(tests[i].json, LYD_JSON, LYD_PARSE_ONLY | LYD_PARSE_OPAQ, 0, LY_SUCCESS, tree);

        assert_int_equal(LY_SUCCESS, ly_out_new_memory(&buffer, 0, &out));
        assert_int_equal(LY_SUCCESS, lyd_print_all(out, tree, LYD_CBOR, 0));
        lyd_free_all(tree);

        assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(UTEST_LYCTX, buffer, (uint32_t)ly_out_printed(out), LYD_CBOR,
                LYD_PARSE_ONLY | LYD_PARSE_OPAQ, 0, &tree));
        ly_out_free(out, NULL, 0);
        free(buffer);

        assert_int_equal(LY_SUCCESS, lyd_print_mem(&json, tree, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
        assert_string_equal(json, tests[i].json);
        free(json);
        lyd_free_all(tree);
    }
}

static void
test_attributes(void **state)
{
    struct lyd_node *tree;
    char *buffer, *json;
    const char *json_input;
    struct ly_out *out;

    json_input = "{"
            "\"cbor-test:cont-root\":{\"lf-root-str\":\"example string\",\"@lf-root-str\":{\"cbor-test:a2\":5}},"
            "\"cbor-test:ll-str\":[\"my-str1\",\"my-str2\",\"my-str3\"],"
            "\"@cbor-test:ll-str\":[null,{\"cbor-test:a2\":562},{\"cbor-test:a2\":25,\"cbor-test:a1\":\"val2\"}]"
            "}";
    CHECK_PARSE_LYD_PARAM(json_input, LYD_JSON, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);

    assert_int_equal(LY_SUCCESS, ly_out_new_memory(&buffer, 0, &out));
    assert_int_equal(LY_SUCCESS, lyd_print_all(out, tree, LYD_CBOR, 0));
    lyd_free_all(tree);

    assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(UTEST_LYCTX, buffer, (uint32_t)ly_out_printed(out), LYD_CBOR,
            0, LYD_VALIDATE_PRESENT, &tree));
    ly_out_free(out, NULL, 0);
    free(buffer);

    assert_int_equal(LY_SUCCESS, lyd_print_mem(&json, tree, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
    assert_string_equal(json, json_input);
    free(json);
    lyd_free_all(tree);
}

static void
test_attributes_parent(void **state)
{
    struct lyd_node *tree;
    char *buffer, *json;
    struct ly_out *out;
    size_t i;

    /* metadata of the parent ("@") followed by metadata of its children */
    const struct test_case tests[] = {
        {
            "leaf",
            "{\"cbor-test:cont-root\":{\"@\":{\"cbor-test:a1\":\"val1\"},\"lf-root-str\":\"x\","
            "\"@lf-root-str\":{\"cbor-test:a2\":5}}}"
        },
        {
            "leaf-list",
            "{\"cbor-test:list-nested\":[{\"@\":{\"cbor-test:a1\":\"val1\"},\"id\":\"a\",\"tags\":[\"t1\",\"t2\"],"
            "\"@tags\":[{\"cbor-test:a2\":1},{\"cbor-test:a2\":2}]}]}"
        },
    };

    /* {"cbor-test:anydata-payload": {"foo": {"@": {"cbor-test:a1": "val1"}, "cbor-test:ll-str": ["a", "b"],
     *  "@cbor-test:ll-str": [{"cbor-test:a2": 1}, {"cbor-test:a2": 2}]}}} */
    const char data1[] = "\xa1\x78\x19" "cbor-test:anydata-payload" "\xa1\x63" "foo" "\xa3"
            "\x61" "@" "\xa1\x6c" "cbor-test:a1" "\x64" "val1"
            "\x70" "cbor-test:ll-str" "\x82\x61" "a" "\x61" "b"
            "\x71" "@cbor-test:ll-str" "\x82\xa1\x6c" "cbor-test:a2" "\x01\xa1\x6c" "cbor-test:a2" "\x02";

    /* {"cbor-test:ll-intg32": ["x"], "@cbor-test:ll-intg32": [null, null]} */
    const char data2[] = "\xa2\x73" "cbor-test:ll-intg32" "\x81\x61" "x" "\x74" "@cbor-test:ll-intg32" "\x82\xf6\xf6";

    for (i = 0; i < sizeof tests / sizeof *tests; ++i) {
        CHECK_PARSE_LYD_PARAM(tests[i].json, LYD_JSON, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);

        assert_int_equal(LY_SUCCESS, ly_out_new_memory(&buffer, 0, &out));
        assert_int_equal(LY_SUCCESS, lyd_print_all(out, tree, LYD_CBOR, 0));
        lyd_free_all(tree);

        assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(UTEST_LYCTX, buffer, (uint32_t)ly_out_printed(out), LYD_CBOR,
                0, LYD_VALIDATE_PRESENT, &tree));
        ly_out_free(out, NULL, 0);
        free(buffer);

        assert_int_equal(LY_SUCCESS, lyd_print_mem(&json, tree, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
        assert_string_equal(json, tests[i].json);
        free(json);
        lyd_free_all(tree);
    }

    /* anydata content is parsed as opaque nodes, the "@" metadata belong to "foo" */
    CHECK_PARSE_LYD_PARAM_LEN(data1, sizeof data1 - 1, LYD_CBOR, 0, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);
    lyd_free_all(tree);

    /* opaque leaf-list instance */
    CHECK_PARSE_LYD_PARAM_LEN(data2, sizeof data2 - 1, LYD_CBOR, LYD_PARSE_ONLY | LYD_PARSE_OPAQ, 0, LY_EVALID, tree);
    CHECK_LOG_CTX("Missing CBOR data instance #2 of cbor-test:ll-intg32 to be coupled with metadata.",
            "/cbor-test:ll-intg32", 1);
}

static void
test_invalid_input(void **state)
{
    struct lyd_node *tree = NULL;

    /* truncated map, the input must not stay referenced for logging after the failed parse */
    CHECK_PARSE_LYD_PARAM_LEN("\xa1", 1, LYD_CBOR, 0, 0, LY_EVALID, tree);
    CHECK_LOG_CTX("Failed to parse CBOR data (not enough data).", NULL, 1);

#if (CBOR_MAJOR_VERSION > 0) || (CBOR_MINOR_VERSION >= 14)
    /* text strings must be checked for invalid characters like in JSON and XML */
    CHECK_PARSE_LYD_PARAM_LEN("\xa1\x70" "cbor-test:lf-str" "\x65" "ab\0cd", 24, LYD_CBOR, LYD_PARSE_ONLY, 0,
            LY_EVALID, tree);
    CHECK_LOG_CTX("Invalid character 0x0.", "/cbor-test:lf-str", 1);
    CHECK_PARSE_LYD_PARAM_LEN("\xa1\x70" "cbor-test:lf-str" "\x62" "a\xff", 21, LYD_CBOR, LYD_PARSE_ONLY, 0,
            LY_EVALID, tree);
    CHECK_LOG_CTX("Invalid character 0xff.", "/cbor-test:lf-str", 1);
    CHECK_PARSE_LYD_PARAM_LEN("\xa1\x70" "cbor-test:lf-str" "\x7f" "\x62" "ab" "\x63" "\0cd" "\xff", 27, LYD_CBOR,
            LYD_PARSE_ONLY, 0, LY_EVALID, tree);
    CHECK_LOG_CTX("Invalid character 0x0.", "/cbor-test:lf-str", 1);
#endif

    assert_int_equal(LY_EVALID, lyd_new_path(NULL, UTEST_LYCTX, "/cbor-test:lf-intg8", "1000", 0, &tree));
    CHECK_LOG_CTX("Value \"1000\" is out of type int8 min/max bounds.", "/cbor-test:lf-intg8", 0);

    /* invalid value with multiple errors allowed */
    CHECK_PARSE_LYD_PARAM_LEN("\xa1\x73" "cbor-test:lf-uintg8" "\x19\x03\xe7", 24, LYD_CBOR, 0,
            LYD_VALIDATE_PRESENT | LYD_VALIDATE_MULTI_ERROR, LY_EVALID, tree);
    CHECK_LOG_CTX("Value \"999\" is out of type uint8 min/max bounds.", "/cbor-test:lf-uintg8", 1);

    /* an error after the metadata of a parsed node must free the node only once */
    {
        const char data[] = "\xa3\x77" "cbor-test:cont-presence" "\xa0\x78\x18" "@cbor-test:cont-presence" "\xa0"
                "\x08\x00";
        struct ly_in *in;

        assert_int_equal(LY_SUCCESS, ly_in_new_memory_chunk(data, sizeof data - 1, &in));
        assert_int_equal(LY_EVALID, lyd_parse_op(UTEST_LYCTX, NULL, in, LYD_CBOR, LYD_TYPE_NOTIF_YANG, 0, &tree, NULL));
        ly_in_free(in, 0);
        CHECK_LOG_CTX("CBOR map key must be string for named identifier format", NULL, 1);
    }

    /* an error in anydata content must not free its first child twice */
    {
        const char data[] = "\xa1\x78\x19" "cbor-test:anydata-payload" "\xa1\x61" "x" "\xa1\x08\x00";

        assert_int_equal(LY_EVALID, lyd_parse_data_mem_len(UTEST_LYCTX, data, sizeof data - 1, LYD_CBOR, 0,
                LYD_VALIDATE_PRESENT, &tree));
        CHECK_LOG_CTX("CBOR map key must be string for named identifier format", "/cbor-test:x", 1);
    }
}

static void
test_negint(void **state)
{
    struct lyd_node *tree;

    /* {"cbor-test:lf-uintg8": -18446744073709551611} */
    const char data1[] = "\xa1\x73" "cbor-test:lf-uintg8" "\x3b\xff\xff\xff\xff\xff\xff\xff\xfa";

    /* {"cbor-test:lf-uintg8": -18446744073709551616} */
    const char data2[] = "\xa1\x73" "cbor-test:lf-uintg8" "\x3b\xff\xff\xff\xff\xff\xff\xff\xff";

    assert_int_equal(LY_EVALID, lyd_parse_data_mem_len(UTEST_LYCTX, data1, sizeof data1 - 1, LYD_CBOR, 0,
            LYD_VALIDATE_PRESENT, &tree));
    CHECK_LOG_CTX("Value \"-18446744073709551611\" is out of type uint8 min/max bounds.", "/cbor-test:lf-uintg8", 1);

    assert_int_equal(LY_EVALID, lyd_parse_data_mem_len(UTEST_LYCTX, data2, sizeof data2 - 1, LYD_CBOR, 0,
            LYD_VALIDATE_PRESENT, &tree));
    CHECK_LOG_CTX("Invalid type uint8 value \"-18446744073709551616\".", "/cbor-test:lf-uintg8", 1);
}

static void
test_anydata_strict(void **state)
{
    struct lyd_node *tree;

    /* {"cbor-test:anydata-payload": {"cbor-test:unknown": "v"}} */
    const char data[] = "\xa1\x78\x19" "cbor-test:anydata-payload" "\xa1\x71" "cbor-test:unknown" "\x61" "v";

    /* unknown anydata content is parsed as opaque nodes */
    assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(UTEST_LYCTX, data, sizeof data - 1, LYD_CBOR, 0,
            LYD_VALIDATE_PRESENT, &tree));
    lyd_free_all(tree);

    /* but not with strict anydata parsing */
    assert_int_equal(LY_EVALID, lyd_parse_data_mem_len(UTEST_LYCTX, data, sizeof data - 1, LYD_CBOR,
            LYD_PARSE_ANYDATA_STRICT, LYD_VALIDATE_PRESENT, &tree));
    CHECK_LOG_CTX("Node \"unknown\" not found in the \"cbor-test\" module.", "/cbor-test:anydata-payload", 1);
}

/* CBOR RESTCONF notification envelope parts */
#define CBOR_ENVP_KEY "\x78\x1a" "ietf-restconf:notification"
#define CBOR_EVENT_TIME "\x69" "eventTime" "\x74" "2013-12-21T00:01:00Z"
#define CBOR_NOTIF "\x75" "cbor-test:notif-alarm" "\xa1" "\x6a" "lf-message" "\x61" "m"

static void
test_restconf_notification(void **state)
{
    struct lyd_node *tree, *ntf;
    struct ly_in *in;
    uint32_t i;
    const char *tests[] = {
        /* eventTime first, as RFC 8040 shows it */
        "\xa1" CBOR_ENVP_KEY "\xa2" CBOR_EVENT_TIME CBOR_NOTIF,
        /* eventTime last, map members are unordered */
        "\xa1" CBOR_ENVP_KEY "\xa2" CBOR_NOTIF CBOR_EVENT_TIME,
        /* indefinite-length map, as the libyang CBOR printer encodes maps */
        "\xa1" CBOR_ENVP_KEY "\xbf" CBOR_NOTIF CBOR_EVENT_TIME "\xff",
        /* indefinite-length strings */
        "\xa1" "\x7f" "\x6e" "ietf-restconf:" "\x6c" "notification" "\xff"
        "\xa2" "\x69" "eventTime" "\x7f" "\x6a" "2013-12-21" "\x6a" "T00:01:00Z" "\xff" CBOR_NOTIF,
    };

    for (i = 0; i < sizeof tests / sizeof *tests; ++i) {
        assert_int_equal(LY_SUCCESS, ly_in_new_memory_chunk(tests[i], strlen(tests[i]), &in));
        assert_int_equal(LY_SUCCESS, lyd_parse_op(UTEST_LYCTX, NULL, in, LYD_CBOR, LYD_TYPE_NOTIF_RESTCONF,
                LYD_PARSE_STRICT, &tree, &ntf));
        ly_in_free(in, 0);

        CHECK_LYD_STRING_PARAM(tree, "{\"ietf-restconf:notification\":{\"eventTime\":\"2013-12-21T00:01:00Z\"}}",
                LYD_JSON, LYD_PRINT_SHRINK);
        CHECK_LYD_STRING_PARAM(ntf, "{\"cbor-test:notif-alarm\":{\"lf-message\":\"m\"}}", LYD_JSON, LYD_PRINT_SHRINK);
        lyd_free_all(tree);
        lyd_free_all(ntf);
    }
}

static void
test_restconf_notification_invalid(void **state)
{
    struct lyd_node *tree, *ntf, *rpc = NULL;
    struct ly_in *in;
    uint32_t i;

    const struct {
        const char *data;
        const char *msg;
        const char *path;
    } tests[] = {
        {
            "\xa1" CBOR_NOTIF,
            "Unexpected object \"cbor-test:notif-alarm\" instead of \"ietf-restconf:notification\".", NULL
        },
        {
            "\xa2" CBOR_ENVP_KEY "\xa0" CBOR_NOTIF,
            "Expected a single CBOR map member \"ietf-restconf:notification\".", NULL
        },
        {
            "\xa1" CBOR_ENVP_KEY "\x01",
            "Expecting CBOR map but unsigned integer found.", NULL
        },
        {
            "\xa1" CBOR_ENVP_KEY "\xa1" CBOR_NOTIF,
            "Missing notification \"eventTime\" node.", NULL
        },
        {
            "\xa1" CBOR_ENVP_KEY "\xa2" "\x69" "eventTime" "\x01" CBOR_NOTIF,
            "Expecting CBOR string but unsigned integer found.", NULL
        },
        {
            "\xa1" CBOR_ENVP_KEY "\xa3" CBOR_EVENT_TIME CBOR_EVENT_TIME CBOR_NOTIF,
            "Duplicate notification \"eventTime\" node.", NULL
        },
        {
            "\xa1" CBOR_ENVP_KEY "\xa2" "\x69" "eventTime" "\x64" "2013" CBOR_NOTIF,
            "Unsatisfied pattern - \"2013\" does not match \"[0-9]{4}-(1[0-2]|0[1-9])-(0[1-9]|[1-2][0-9]|3[0-1])"
            "T(0[0-9]|1[0-9]|2[0-3]):[0-5][0-9]:([0-5][0-9]|60)(\\.[0-9]+)?"
            "(Z|[\\+\\-]((1[0-3]|0[0-9]):([0-5][0-9])|14:00))?\".", "/yang:date-and-time"
        },
        {
            "\xa1" CBOR_ENVP_KEY "\xa1" CBOR_EVENT_TIME,
            "Missing the operation node.", NULL
        },
    };

    for (i = 0; i < sizeof tests / sizeof *tests; ++i) {
        assert_int_equal(LY_SUCCESS, ly_in_new_memory_chunk(tests[i].data, strlen(tests[i].data), &in));
        assert_int_equal(LY_EVALID, lyd_parse_op(UTEST_LYCTX, NULL, in, LYD_CBOR, LYD_TYPE_NOTIF_RESTCONF, 0,
                &tree, &ntf));
        CHECK_LOG_CTX(tests[i].msg, tests[i].path, 1);
        ly_in_free(in, 0);
        lyd_free_all(tree);
    }

    /* unknown data length */
    assert_int_equal(LY_SUCCESS, ly_in_new_memory(tests[0].data, &in));
    assert_int_equal(LY_EVALID, lyd_parse_op(UTEST_LYCTX, NULL, in, LYD_CBOR, LYD_TYPE_NOTIF_RESTCONF, 0, &tree, &ntf));
    CHECK_LOG_CTX("Failed to parse CBOR data (unknown data length).", NULL, 0);
    ly_in_free(in, 0);

    /* RESTCONF RPC is not supported in CBOR */
    assert_int_equal(LY_SUCCESS, lyd_new_inner(NULL, ly_ctx_get_module_implemented(UTEST_LYCTX, "cbor-test"),
            "rpc-reset", 0, &rpc));
    assert_int_equal(LY_SUCCESS, ly_in_new_memory_chunk(tests[0].data, strlen(tests[0].data), &in));
    assert_int_equal(LY_EINVAL, lyd_parse_op(UTEST_LYCTX, rpc, in, LYD_CBOR, LYD_TYPE_RPC_RESTCONF, 0, &tree, NULL));
    CHECK_LOG_CTX("Invalid argument (format == LYD_XML) || (format == LYD_JSON) (lyd_parse_op()).", NULL, 0);
    ly_in_free(in, 0);
    lyd_free_tree(rpc);
}

int
main(void)
{
    const struct CMUnitTest tests[] = {
        UTEST(test_node, setup),
        UTEST(test_nested_list, setup),
        UTEST(test_operations, setup),
        UTEST(test_structure, setup),
        UTEST(test_schema_mount, setup),
        UTEST(test_opaque, setup),
        UTEST(test_opaque_list, setup),
        UTEST(test_attributes, setup),
        UTEST(test_attributes_parent, setup),
        UTEST(test_invalid_input, setup),
        UTEST(test_negint, setup),
        UTEST(test_anydata_strict, setup),
        UTEST(test_restconf_notification, setup),
        UTEST(test_restconf_notification_invalid, setup),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
