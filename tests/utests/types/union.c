/**
 * @file union.c
 * @author Adam Piecek <piecek@cesnet.cz>
 * @author Michal Vasko <mvasko@cesnet.cz>
 * @brief test for built-in enumeration type
 *
 * Copyright (c) 2021 - 2026 CESNET, z.s.p.o.
 *
 * This source code is licensed under BSD 3-Clause License (the "License").
 * You may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     https://opensource.org/licenses/BSD-3-Clause
 */

/* INCLUDE UTEST HEADER */
#define  _UTEST_MAIN_
#include "../utests.h"

/* LOCAL INCLUDE HEADERS */
#include "libyang.h"

#define MODULE_CREATE_YANG(MOD_NAME, NODES) \
    "module " MOD_NAME " {\n" \
    "  yang-version 1.1;\n" \
    "  namespace \"urn:tests:" MOD_NAME "\";\n" \
    "  prefix pref;\n" \
    NODES \
    "}\n"

#define TEST_SUCCESS_XML2(XML1, MOD_NAME, NAMESPACES, NODE_NAME, DATA, TYPE, ...) \
    { \
        struct lyd_node *tree; \
        const char *data = XML1 "<" NODE_NAME " xmlns=\"urn:tests:" MOD_NAME "\" " NAMESPACES ">" DATA "</" NODE_NAME ">"; \
        CHECK_PARSE_LYD_PARAM(data, LYD_XML, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree); \
        CHECK_LYD_NODE_TERM((struct lyd_node_term *)tree, 0, 0, 1, 0, 1, TYPE, __VA_ARGS__); \
        lyd_free_all(tree); \
    }

#define TEST_ERROR_XML2(XML1, MOD_NAME, NAMESPACES, NODE_NAME, DATA, RET) \
    {\
        struct lyd_node *tree; \
        const char *data = XML1 "<" NODE_NAME " xmlns=\"urn:tests:" MOD_NAME "\" " NAMESPACES ">" DATA "</" NODE_NAME ">"; \
        CHECK_PARSE_LYD_PARAM(data, LYD_XML, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, RET, tree); \
        assert_null(tree); \
    }

#define TEST_SUCCESS_LYB(MOD_NAME, NODE_NAME, DATA) \
    { \
        struct lyd_node *tree_1; \
        struct lyd_node *tree_2; \
        char *xml_out, *data; \
        uint32_t xml_len; \
        data = "<" NODE_NAME " xmlns=\"urn:tests:" MOD_NAME "\">" DATA "</" NODE_NAME ">"; \
        CHECK_PARSE_LYD_PARAM(data, LYD_XML, LYD_PARSE_ONLY | LYD_PARSE_STRICT, 0, LY_SUCCESS, tree_1); \
        assert_int_equal(utest_lyd_print_mem_len(&xml_out, &xml_len, tree_1, LYD_LYB, LYD_PRINT_SIBLINGS), 0); \
        assert_int_equal(LY_SUCCESS, lyd_parse_data_mem_len(UTEST_LYCTX, xml_out, xml_len, LYD_LYB, \
                LYD_PARSE_ONLY | LYD_PARSE_STRICT, 0, &tree_2)); \
        assert_non_null(tree_2); \
        CHECK_LYD(tree_1, tree_2); \
        free(xml_out); \
        lyd_free_all(tree_1); \
        lyd_free_all(tree_2); \
    }

static void
test_data_xml(void **state)
{
    const char *schema;
    const int val1[] = {0};

    /* xml test */
    schema = MODULE_CREATE_YANG("defs", "identity ident1; identity ident2 {base ident1;}"
            "leaf un1 {type union {"
            "    type leafref {path /int8; require-instance true;}"
            "    type leafref {path /int64; require-instance true;}"
            "    type union { type identityref {base ident1;} type instance-identifier {require-instance true;} }"
            "    type string {length 1..20;}}}"
            "leaf int8 {type int8 {range 10..20;}}"
            "leaf int64 {type int64;}"
            "leaf-list llist {type string;}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, NULL);

    TEST_SUCCESS_XML2("<int8 xmlns=\"urn:tests:defs\">12</int8>",
            "defs", "", "un1", "12", UNION, "12", INT8, "12", 12);

    TEST_SUCCESS_XML2("<int8 xmlns=\"urn:tests:defs\">12</int8>",
            "defs", "", "un1", "2", UNION, "2", STRING, "2");

    TEST_SUCCESS_XML2("<int8 xmlns=\"urn:tests:defs\">10</int8>",
            "defs", "xmlns:x=\"urn:tests:defs\"", "un1", "x:ident2", UNION, "defs:ident2", IDENT, "defs:ident2", "ident2");

    TEST_SUCCESS_XML2("<int8 xmlns=\"urn:tests:defs\">10</int8>",
            "defs", "xmlns:x=\"urn:tests:defs\"", "un1", "x:ident55", UNION, "x:ident55", STRING, "x:ident55");

    TEST_SUCCESS_XML2("<llist xmlns=\"urn:tests:defs\">x</llist>"
            "<llist xmlns=\"urn:tests:defs\">y</llist>",
            "defs", "xmlns:x=\"urn:tests:defs\"", "un1", "/x:llist[.='y']", UNION, "/defs:llist[.='y']",
            INST, "/defs:llist[.='y']", val1);

    TEST_SUCCESS_XML2("<llist xmlns=\"urn:tests:defs\">x</llist>"
            "<llist xmlns=\"urn:tests:defs\">y</llist>",
            "defs", "xmlns:x=\"urn:tests:defs\"", "un1", "/x:llist[3]", UNION, "/x:llist[3]",
            STRING, "/x:llist[3]");

    /* invalid value */
    TEST_ERROR_XML2("",
            "defs", "", "un1", "123456789012345678901", LY_EVALID);
    CHECK_LOG_CTX("Invalid union value \"123456789012345678901\" - no matching subtype found:\n"
            "    ly2 leafref: Invalid leafref value \"123456789012345678901\" - no target instance \"/int8\" with the same value.\n"
            "    ly2 leafref: Invalid leafref value \"123456789012345678901\" - no target instance \"/int64\" with the same value.\n"
            "    ly2 identityref: Invalid identityref \"123456789012345678901\" value - identity not found in module \"defs\".\n"
            "    ly2 instance-identifier: Invalid instance-identifier \"123456789012345678901\" value - syntax error.\n"
            "    ly2 string: Unsatisfied length - string \"123456789012345678901\" length is not allowed.\n",
            "/defs:un1", 1);
}

static void
test_data_json(void **state)
{
    const char *schema, *data;
    struct lyd_node *tree;

    /* xml test */
    schema = MODULE_CREATE_YANG("defs", "leaf un21 {type union {type uint8; type string;}}"
            "leaf un22 {type union {type uint16; type string;}}"
            "leaf un2 {type union {type leafref {path /un21; require-instance false;} type leafref {path /un22; require-instance false;}}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, NULL);

    data = "{\"defs:un2\":\"str\"}";
    CHECK_PARSE_LYD_PARAM(data, LYD_JSON, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);
    CHECK_LYD_STRING_PARAM(tree, data, LYD_JSON, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS);
    lyd_free_all(tree);
}

static void
test_plugin_lyb(void **state)
{
    const char *schema;

    schema = MODULE_CREATE_YANG("lyb",
            "leaf int8 {type int8 {range 10..20;}}"
            "leaf un1 {type union {"
            "    type leafref {path /int8; require-instance true;}"
            "    type string;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, NULL);
    TEST_SUCCESS_LYB("lyb", "un1", "12");
    TEST_SUCCESS_LYB("lyb", "un1", "some_string");
    TEST_SUCCESS_LYB("lyb", "un1", "");
}

static void
test_plugin_sort(void **state)
{
    const char *v1, *v2;
    const char *schema;
    struct lys_module *mod;
    struct lyd_value val1 = {0}, val2 = {0};
    struct lyplg_type *type = NULL;
    struct lysc_type *lysc_type;
    struct ly_err_item *err = NULL;

    schema = MODULE_CREATE_YANG("sort", "leaf-list ll {type union {type uint16; type int16;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaflist *)mod->compiled->data)->type;
    type = lysc_get_type_plugin(lysc_type->plugin_ref);

    v1 = "1";
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, v1, strlen(v1) * 8,
            0, LY_VALUE_JSON, NULL, LYD_VALHINT_DECNUM, NULL, &val1, NULL, &err));
    v2 = "-1";
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, v2, strlen(v2) * 8,
            0, LY_VALUE_JSON, NULL, LYD_VALHINT_DECNUM, NULL, &val2, NULL, &err));
    assert_true(0 < type->sort(UTEST_LYCTX, &val1, &val2));
    assert_int_equal(0, type->sort(UTEST_LYCTX, &val1, &val1));
    assert_true(0 > type->sort(UTEST_LYCTX, &val2, &val1));
    type->free(UTEST_LYCTX, &val1);
    type->free(UTEST_LYCTX, &val2);

    v1 = "-1";
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, v1, strlen(v1) * 8,
            0, LY_VALUE_JSON, NULL, LYD_VALHINT_DECNUM, NULL, &val1, NULL, &err));
    v2 = "-2";
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, v2, strlen(v2) * 8,
            0, LY_VALUE_JSON, NULL, LYD_VALHINT_DECNUM, NULL, &val2, NULL, &err));
    assert_true(0 < type->sort(UTEST_LYCTX, &val1, &val2));
    assert_true(0 > type->sort(UTEST_LYCTX, &val2, &val1));
    type->free(UTEST_LYCTX, &val1);
    type->free(UTEST_LYCTX, &val2);
}

static void
test_validation(void **state)
{
    const char *schema, *data;
    struct lyd_node *tree;
    char *out;
    uint32_t out_len;

    schema = MODULE_CREATE_YANG("val",
            "leaf l1 {\n"
            "  type union {\n"
            "   type uint32 {\n"
            "      range \"0..1048575\";\n"
            "    }\n"
            "    type enumeration {\n"
            "      enum auto;\n"
            "    }\n"
            "  }\n"
            "}\n"
            "leaf int8 {type int8 {range 10..20;}}\n"
            "leaf l2 {\n"
            "  type union {\n"
            "    type leafref {path /int8; require-instance true;}\n"
            "    type string;\n"
            "  }\n"
            "}\n");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, NULL);

    /* parse from LYB */
    data = "<l1 xmlns=\"urn:tests:val\">auto</l1><int8 xmlns=\"urn:tests:val\">15</int8><l2 xmlns=\"urn:tests:val\">15</l2>";
    CHECK_PARSE_LYD_PARAM(data, LYD_XML, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);
    assert_int_equal(LY_SUCCESS,
            utest_lyd_print_mem_len(&out, &out_len, tree, LYD_LYB, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
    lyd_free_all(tree);
    CHECK_PARSE_LYD_PARAM_LEN(out, out_len, LYD_LYB, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);
    free(out);

    /* validate */
    assert_int_equal(LY_SUCCESS, lyd_validate_all(&tree, NULL, LYD_VALIDATE_PRESENT, NULL));

    /* print and compare */
    assert_int_equal(LY_SUCCESS, lyd_print_mem(&out, tree, LYD_XML, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
    assert_string_equal(out, data);

    free(out);
    lyd_free_all(tree);

    schema = MODULE_CREATE_YANG("lref",
            "container test {\n"
            "    list a {\n"
            "        key \"name\";\n"
            "        leaf name {\n"
            "            type enumeration {\n"
            "                enum zero;\n"
            "                enum one;\n"
            "                enum two;\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "\n"
            "    list b {\n"
            "        key \"name\";\n"
            "        leaf name {\n"
            "            type uint32;\n"
            "        }\n"
            "    }\n"
            "\n"
            "    list community {\n"
            "        key \"name\";\n"
            "        leaf name {\n"
            "            type string;\n"
            "        }\n"
            "        leaf view {\n"
            "            type union {\n"
            "                type leafref {\n"
            "                    path \"../../a/name\";\n"
            "                }\n"
            "                type leafref {\n"
            "                    path \"../../b/name\";\n"
            "                }\n"
            "            }\n"
            "        }\n"
            "    }\n"
            "}\n");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, NULL);

    /* parse from LYB #1 */
    data = "<test xmlns=\"urn:tests:lref\"><b><name>2</name></b><community><name>test</name><view>2</view></community></test>";
    CHECK_PARSE_LYD_PARAM(data, LYD_XML, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);
    assert_int_equal(LY_SUCCESS,
            utest_lyd_print_mem_len(&out, &out_len, tree, LYD_LYB, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
    lyd_free_all(tree);
    CHECK_PARSE_LYD_PARAM_LEN(out, out_len, LYD_LYB, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);
    free(out);
    lyd_free_all(tree);

    /* parse from LYB #2 */
    data = "<test xmlns=\"urn:tests:lref\"><a><name>one</name></a><community><name>test</name><view>one</view></community></test>";
    CHECK_PARSE_LYD_PARAM(data, LYD_XML, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);
    assert_int_equal(LY_SUCCESS,
            utest_lyd_print_mem_len(&out, &out_len, tree, LYD_LYB, LYD_PRINT_SHRINK | LYD_PRINT_SIBLINGS));
    lyd_free_all(tree);
    CHECK_PARSE_LYD_PARAM_LEN(out, out_len, LYD_LYB, LYD_PARSE_STRICT, LYD_VALIDATE_PRESENT, LY_SUCCESS, tree);
    free(out);

    /* remove the target and create another, which is represented the same way in LYB */
    lyd_free_tree(lyd_child(tree));
    assert_int_equal(LY_SUCCESS, lyd_new_list(tree, NULL, "b", 0, NULL, "1"));
    assert_int_equal(LY_EVALID, lyd_validate_all(&tree, NULL, LYD_VALIDATE_PRESENT, NULL));
    CHECK_LOG_CTX("Invalid LYB union value - no matching subtype found:\n"
            "    ly2 leafref: Invalid leafref value \"one\" - no target instance \"../../a/name\" with the same value.\n"
            "    ly2 leafref: Invalid leafref value \"one\" - no target instance \"../../b/name\" with the same value.\n",
            "/lref:test/community[name='test']/view", 0);

    lyd_free_all(tree);
}

static void
test_validation_store_only(void **state)
{
    const char *schema, *val_text = NULL;
    struct ly_err_item *err = NULL;
    struct lys_module *mod;
    struct lyd_value value = {0};
    struct lyplg_type *type = NULL;
    struct lysc_type *lysc_type;
    struct lyd_node *root, *node;
    char *str;

    schema = MODULE_CREATE_YANG("base",
            "leaf l1 {\n"
            "  type union {\n"
            "    type string {\n"
            "      pattern \"[A-Z]\";\n"
            "    }\n"
            "    type int8 {\n"
            "      range 1..5;\n"
            "    }\n"
            "  }\n"
            "}\n");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaf *)mod->compiled->data)->type;
    type = lysc_get_type_plugin(lysc_type->plugin_ref);

    /* check proper type */
    assert_string_equal("ly2 union", type->id);

    /* with LYPLG_TYPE_STORE_ONLY and correct validation */
    err = NULL;
    val_text = "1";
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, val_text, strlen(val_text) * 8,
            LYPLG_TYPE_STORE_ONLY, LY_VALUE_CANON, NULL, LYD_VALHINT_STRING | LYD_VALHINT_DECNUM, NULL, &value, NULL, &err));
    assert_int_equal(value.subvalue->value.realtype->basetype, LY_TYPE_INT8);
    type->free(UTEST_LYCTX, &value);
    ly_err_free(err);

    /* with LYPLG_TYPE_STORE_ONLY and incorrect validation */
    err = NULL;
    val_text = "6";
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, val_text, strlen(val_text) * 8,
            LYPLG_TYPE_STORE_ONLY, LY_VALUE_CANON, NULL, LYD_VALHINT_STRING | LYD_VALHINT_DECNUM, NULL, &value, NULL, &err));
    assert_int_equal(value.subvalue->value.realtype->basetype, LY_TYPE_STRING);
    type->free(UTEST_LYCTX, &value);
    ly_err_free(err);

    /* without LYPLG_TYPE_STORE_ONLY and incorrect validation */
    err = NULL;
    val_text = "10";
    assert_int_equal(LY_EVALID, type->store(UTEST_LYCTX, lysc_type, val_text, strlen(val_text) * 8,
            0, LY_VALUE_CANON, NULL, LYD_VALHINT_STRING | LYD_VALHINT_DECNUM, NULL, &value, NULL, &err));
    ly_err_free(err);
    UTEST_LOG_CTX_CLEAN;

    /* with LYPLG_TYPE_STORE_ONLY and LYB print */
    val_text = "zz9";
    assert_int_equal(LY_SUCCESS, lyd_new_path2(NULL, UTEST_LYCTX, "/base:l1", val_text, 0, 0, LYD_NEW_VAL_STORE_ONLY, &root, &node));
    assert_string_equal(lyd_get_value(node), val_text);
    assert_int_equal(LY_SUCCESS, lyd_print_mem(&str, root, LYD_LYB, 0));
    free(str);
    assert_string_equal(lyd_get_value(node), val_text);
    assert_int_equal(LY_SUCCESS, lyd_print_mem(&str, root, LYD_XML, 0));
    free(str);
    assert_int_equal(LY_SUCCESS, lyd_print_mem(&str, root, LYD_LYB, 0));
    free(str);
    lyd_free_tree(root);
}

static void
test_store_lyb(void **state)
{
    const char *schema;
    struct lys_module *mod;
    struct lyd_value value = {0};
    struct lyplg_type *type = NULL;
    struct lysc_type *lysc_type;
    struct lysc_type_union *type_u;
    struct ly_err_item *err = NULL;
    const char *printed;
    uint64_t printed_bits;
    ly_bool dynamic;
    /* LYB-pinned values: member type index followed by the member type value (string "50", uint32 50) */
    uint8_t lyb_str[3] = {1, '5', '0'};
    uint8_t lyb_u32[5] = {0, 0x32, 0, 0, 0};
    /* LYB-pinned values of other member types (uint8 30, leafref value 10) */
    uint8_t lyb_u8r[2] = {0, 30};
    uint8_t lyb_lref[2] = {0, 10};

    schema = MODULE_CREATE_YANG("lybs",
            "leaf l {type union {type uint32; type string; type int8;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaf *)mod->compiled->data)->type;
    type = lysc_get_type_plugin(lysc_type->plugin_ref);
    assert_string_equal("ly2 union", type->id);

    /* a value pinned to a member type that the first matching member would accept, too, keeps its member */
    err = NULL;
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, lyb_str, sizeof lyb_str * 8,
            0, LY_VALUE_LYB, NULL, LYD_VALHINT_STRING, NULL, &value, NULL, &err));
    assert_null(err);
    assert_ptr_equal(lysc_type, value.realtype);
    assert_int_equal(LY_VALUE_LYB, value.subvalue->format);
    assert_int_equal(LY_TYPE_STRING, value.subvalue->value.realtype->basetype);
    assert_string_equal("50", lyd_value_get_canonical(UTEST_LYCTX, &value));

    /* the pinned member type is kept through validation (no re-resolution to uint32) */
    err = NULL;
    assert_int_equal(LY_SUCCESS, type->validate_tree(UTEST_LYCTX, lysc_type, NULL, NULL, NULL, &value, &err));
    assert_null(err);
    assert_int_equal(LY_TYPE_STRING, value.subvalue->value.realtype->basetype);

    /* the value is printed by the pinned member type */
    printed = type->print(UTEST_LYCTX, &value, LY_VALUE_JSON, NULL, &dynamic, &printed_bits);
    assert_non_null(printed);
    assert_string_equal("50", printed);
    if (dynamic) {
        free((void *)printed);
    }

    /* the stored binary value is kept as is, pinning the member type */
    printed = type->print(UTEST_LYCTX, &value, LY_VALUE_LYB, NULL, &dynamic, &printed_bits);
    assert_non_null(printed);
    assert_int_equal(0, dynamic);
    assert_int_equal(sizeof lyb_str * 8, printed_bits);
    assert_memory_equal(printed, lyb_str, sizeof lyb_str);
    type->free(UTEST_LYCTX, &value);

    /* prefix data are irrelevant for binary values and must not be asserted */
    err = NULL;
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, lyb_str, sizeof lyb_str * 8,
            0, LY_VALUE_LYB, (void *)mod, LYD_VALHINT_STRING, NULL, &value, NULL, &err));
    assert_null(err);
    assert_null(value.subvalue->prefix_data);
    type->free(UTEST_LYCTX, &value);

    /* two members with the same basetype are still distinguished by the pinned index */
    schema = MODULE_CREATE_YANG("lybs2",
            "leaf l {type union {type uint32; type uint32;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaf *)mod->compiled->data)->type;
    type_u = (struct lysc_type_union *)lysc_type;

    err = NULL;
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, lyb_u32, sizeof lyb_u32 * 8,
            0, LY_VALUE_LYB, NULL, LYD_VALHINT_DECNUM, NULL, &value, NULL, &err));
    assert_null(err);
    assert_ptr_equal(type_u->types[0], value.subvalue->value.realtype);
    type->free(UTEST_LYCTX, &value);

    err = NULL;
    lyb_u32[0] = 1;
    assert_int_equal(LY_SUCCESS, type->store(UTEST_LYCTX, lysc_type, lyb_u32, sizeof lyb_u32 * 8,
            0, LY_VALUE_LYB, NULL, LYD_VALHINT_DECNUM, NULL, &value, NULL, &err));
    assert_null(err);
    assert_ptr_equal(type_u->types[1], value.subvalue->value.realtype);
    type->free(UTEST_LYCTX, &value);

    /* an out-of-bounds pinned member type index is a data error, not a crash */
    err = NULL;
    lyb_u32[0] = 2;
    assert_int_equal(LY_EVALID, type->store(UTEST_LYCTX, lysc_type, lyb_u32, sizeof lyb_u32 * 8,
            0, LY_VALUE_LYB, NULL, LYD_VALHINT_DECNUM, NULL, &value, NULL, &err));
    assert_non_null(err);
    CHECK_STRING(err->msg, "Invalid LYB union type index 2 (type count 2).");
    ly_err_free(err);

    /* a too short binary value is a data error, too */
    err = NULL;
    assert_int_equal(LY_EVALID, type->store(UTEST_LYCTX, lysc_type, "", 0,
            0, LY_VALUE_LYB, NULL, 0, NULL, &value, NULL, &err));
    assert_non_null(err);
    CHECK_STRING(err->msg, "Invalid LYB union value size 0 b (expected at least 8 b).");
    ly_err_free(err);

    /* member type rejection is propagated */
    schema = MODULE_CREATE_YANG("lybs3",
            "leaf l {type union {type uint8 {range 10..20;} type string;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaf *)mod->compiled->data)->type;

    err = NULL;
    assert_int_equal(LY_EVALID, type->store(UTEST_LYCTX, lysc_type, lyb_u8r, sizeof lyb_u8r * 8,
            0, LY_VALUE_LYB, NULL, LYD_VALHINT_DECNUM, NULL, &value, NULL, &err));
    assert_non_null(err);
    ly_err_free(err);

    /* pending value validation is propagated, too */
    schema = MODULE_CREATE_YANG("lybs4",
            "leaf target {type int8;}"
            "leaf l {type union {type leafref {path ../target; require-instance true;} type string;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaf *)mod->compiled->data->next)->type;

    err = NULL;
    assert_int_equal(LY_EINCOMPLETE, type->store(UTEST_LYCTX, lysc_type, lyb_lref, sizeof lyb_lref * 8,
            0, LY_VALUE_LYB, NULL, LYD_VALHINT_DECNUM, NULL, &value, NULL, &err));
    assert_int_equal(LY_TYPE_INT8, value.subvalue->value.realtype->basetype);
    type->free(UTEST_LYCTX, &value);
    ly_err_free(err);
}

static void
test_store_union_idx(void **state)
{
    const char *schema;
    struct lys_module *mod;
    struct lyd_value value = {0};
    struct lyplg_type *type = NULL;
    struct lysc_type *lysc_type;
    struct lysc_type_union *type_u;
    struct ly_err_item *err = NULL;
    const char *printed;
    uint64_t printed_bits;
    ly_bool dynamic;

    schema = MODULE_CREATE_YANG("idx",
            "leaf l {type union {type uint32; type string;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaf *)mod->compiled->data)->type;
    type = lysc_get_type_plugin(lysc_type->plugin_ref);
    type_u = (struct lysc_type_union *)lysc_type;
    assert_string_equal("ly2 union", type->id);

    /* a value stored with a member type index keeps that member resolved, without any LYB data needed */
    err = NULL;
    assert_int_equal(LY_SUCCESS, lyplg_type_store_union_idx(UTEST_LYCTX, lysc_type, 1, "50", 2 * 8,
            0, LY_VALUE_CANON, NULL, LYD_VALHINT_STRING, NULL, &value, &err));
    assert_null(err);
    assert_ptr_equal(lysc_type, value.realtype);
    assert_int_equal(LY_VALUE_LYB, value.subvalue->format);
    assert_ptr_equal(type_u->types[1], value.subvalue->value.realtype);
    assert_null(value.subvalue->prefix_data);
    assert_string_equal("50", lyd_value_get_canonical(UTEST_LYCTX, &value));

    /* the pinned member type is kept through validation (no re-resolution to uint32) */
    err = NULL;
    assert_int_equal(LY_SUCCESS, type->validate_tree(UTEST_LYCTX, lysc_type, NULL, NULL, NULL, &value, &err));
    assert_null(err);
    assert_ptr_equal(type_u->types[1], value.subvalue->value.realtype);

    /* the value is printed by the pinned member type */
    printed = type->print(UTEST_LYCTX, &value, LY_VALUE_JSON, NULL, &dynamic, &printed_bits);
    assert_non_null(printed);
    assert_string_equal("50", printed);
    if (dynamic) {
        free((void *)printed);
    }

    /* the internally created binary value pins the member type */
    printed = type->print(UTEST_LYCTX, &value, LY_VALUE_LYB, NULL, &dynamic, &printed_bits);
    assert_non_null(printed);
    assert_int_equal(0, dynamic);
    assert_int_equal(3 * 8, printed_bits);
    assert_memory_equal(printed, "\x01" "50", 3);
    type->free(UTEST_LYCTX, &value);

    /* two members with the same basetype are still distinguished by the member type index */
    schema = MODULE_CREATE_YANG("idx2",
            "leaf l {type union {type uint32; type uint32;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaf *)mod->compiled->data)->type;
    type_u = (struct lysc_type_union *)lysc_type;

    err = NULL;
    assert_int_equal(LY_SUCCESS, lyplg_type_store_union_idx(UTEST_LYCTX, lysc_type, 0, "50", 2 * 8,
            0, LY_VALUE_CANON, NULL, LYD_VALHINT_DECNUM, NULL, &value, &err));
    assert_null(err);
    assert_ptr_equal(type_u->types[0], value.subvalue->value.realtype);
    type->free(UTEST_LYCTX, &value);

    err = NULL;
    assert_int_equal(LY_SUCCESS, lyplg_type_store_union_idx(UTEST_LYCTX, lysc_type, 1, "50", 2 * 8,
            0, LY_VALUE_CANON, NULL, LYD_VALHINT_DECNUM, NULL, &value, &err));
    assert_null(err);
    assert_ptr_equal(type_u->types[1], value.subvalue->value.realtype);
    type->free(UTEST_LYCTX, &value);

    /* an out-of-range or stale member type index is a data error, not an assert/crash */
    err = NULL;
    assert_int_equal(LY_EINVAL, lyplg_type_store_union_idx(UTEST_LYCTX, lysc_type, 2, "50", 2 * 8,
            0, LY_VALUE_CANON, NULL, LYD_VALHINT_DECNUM, NULL, &value, &err));
    assert_null(err);
    UTEST_LOG_CTX_CLEAN;

    /* member type rejection is propagated */
    err = NULL;
    assert_int_equal(LY_EVALID, lyplg_type_store_union_idx(UTEST_LYCTX, lysc_type, 0, "x", 1 * 8,
            0, LY_VALUE_CANON, NULL, LYD_VALHINT_STRING, NULL, &value, &err));
    assert_non_null(err);
    ly_err_free(err);

    /* pending value validation is propagated, too */
    schema = MODULE_CREATE_YANG("idx3",
            "leaf target {type int8;}"
            "leaf l {type union {type leafref {path ../target; require-instance true;} type string;}}");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, &mod);
    lysc_type = ((struct lysc_node_leaf *)mod->compiled->data->next)->type;

    err = NULL;
    assert_int_equal(LY_EINCOMPLETE, lyplg_type_store_union_idx(UTEST_LYCTX, lysc_type, 0, "10", 2 * 8,
            0, LY_VALUE_CANON, NULL, LYD_VALHINT_DECNUM, NULL, &value, &err));
    assert_int_equal(LY_TYPE_INT8, value.subvalue->value.realtype->basetype);
    assert_int_equal(LY_VALUE_LYB, value.subvalue->format);
    type->free(UTEST_LYCTX, &value);
    ly_err_free(err);
}

static void
test_datetime_original(void **state)
{
    const char *schema, *data;
    struct lyd_node *tree, *dup = NULL;

    /* union original is copied without the following input byte, so member types
     * that read the value as a C string must still see a terminating zero */
    schema = MODULE_CREATE_YANG("times",
            "import ietf-yang-types { prefix yang; }"
            "leaf dt { type union { type yang:date-and-time; type string; } }"
            "leaf tnz { type union { type yang:time-no-zone; type string; } }");
    UTEST_ADD_MODULE(schema, LYS_IN_YANG, NULL, NULL);

    data = "{\"times:dt\":\"2024-01-01T00:00:00+00:00\"}";
    CHECK_PARSE_LYD_PARAM(data, LYD_JSON, LYD_PARSE_ONLY, 0, LY_SUCCESS, tree);
    assert_int_equal(LY_SUCCESS, lyd_dup_single(tree, NULL, LYD_DUP_RECURSIVE, &dup));
    assert_int_equal(LY_SUCCESS, lyd_validate_all(&dup, NULL, LYD_VALIDATE_PRESENT, NULL));
    lyd_free_all(tree);
    lyd_free_all(dup);

    data = "{\"times:tnz\":\"00:00:00\"}";
    CHECK_PARSE_LYD_PARAM(data, LYD_JSON, LYD_PARSE_ONLY | LYD_PARSE_STORE_ONLY, 0, LY_SUCCESS, tree);
    lyd_free_all(tree);

    data = "<dt xmlns=\"urn:tests:times\">2024-01-01T00:00:00+00:00</dt>";
    CHECK_PARSE_LYD_PARAM(data, LYD_XML, LYD_PARSE_ONLY, 0, LY_SUCCESS, tree);
    lyd_free_all(tree);
}

int
main(void)
{
    const struct CMUnitTest tests[] = {
        UTEST(test_data_xml),
        UTEST(test_data_json),
        UTEST(test_plugin_lyb),
        UTEST(test_plugin_sort),
        UTEST(test_validation),
        UTEST(test_validation_store_only),
        UTEST(test_store_lyb),
        UTEST(test_store_union_idx),
        UTEST(test_datetime_original),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
