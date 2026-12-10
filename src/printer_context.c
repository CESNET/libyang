/**
 * @file printer_context.c
 * @author Michal Vasko <mvasko@cesnet.cz>
 * @brief Compiled context printer
 *
 * Copyright (c) 2024 - 2026 CESNET, z.s.p.o.
 *
 * This source code is licensed under BSD 3-Clause License (the "License").
 * You may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     https://opensource.org/licenses/BSD-3-Clause
 */

#include "printer_context.h"

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "compat.h"
#include "hash_table_internal.h"
#include "log.h"
#include "ly_array.h"
#include "ly_common.h"
#include "plugins_exts.h"
#include "plugins_internal.h"
#include "tree_schema_internal.h"
#include "xpath.h"

/**
 * @brief Get the size of a sized array.
 *
 * @param[in] ARRAY Sized array.
 * @return Size of @p ARRAY.
 */
#define CTXS_SIZED_ARRAY(ARRAY) \
        (ARRAY ? LY_CTXP_MEM_SIZE(sizeof(LYA_COUNT_T)) : 0) + LY_CTXP_MEM_SIZE(LYA_COUNT(ARRAY) * sizeof *ARRAY)

/**
 * @brief Print (serialize) a sized array.
 *
 * @param[in] ORIG_ARRAY Sized array to print.
 * @param[in,out] ARRAY Printed sized array.
 * @param[in,out] PC Context for printing YANG context.
 */
#define CTXP_SIZED_ARRAY(ORIG_ARRAY, ARRAY, PC) \
        if (ORIG_ARRAY) { \
            LYA_COUNT_T count = LYA_COUNT(ORIG_ARRAY); \
            ctxp_write(&count, sizeof count, PC, NULL); \
            ly_ctxp_alloc(count * sizeof *(ORIG_ARRAY), PC, (void **)&(ARRAY)); \
        } else { \
            ARRAY = NULL; \
        }

/**
 * @brief Print a structure that is optional (may be NULL).
 *
 * @param[in] FUNC Function to call to fill the structure.
 * @param[in] ORIG_PTR Pointer to the structure to print.
 * @param[in] PTR Pointer to the printed structure.
 * @param[in,out] PC Context for printing YANG context.
 * @param[in,out] MEM mem.
 */
#define CTXP_OPTIONAL_STRUCT(FUNC, ORIG_PTR, PTR, PC) \
        if (ORIG_PTR) { \
            ly_ctxp_alloc(sizeof *(PTR), PC, (void **)&(PTR)); \
            FUNC(ORIG_PTR, PTR, PC); \
        } else { \
            PTR = NULL; \
        }

static void ctxp_node(const struct lysc_node *orig_node, struct lysc_node *node, struct ly_ctxp_ctx *pc);

static void
ctxs_dict_strings(const struct ly_ht *ht, int *size)
{
    struct ly_ht_rec *rec;
    struct ly_dict_rec *dict_rec;

    LYHT_ITER_ALL_RECS(ht, rec) {
        dict_rec = (struct ly_dict_rec *)&rec->val;

        /* strings */
        *size += LY_CTXP_MEM_SIZE(strlen(dict_rec->value) + 1);
    }
}

static void
ctxs_exts(const struct lysc_ext_instance *exts, struct ly_ht *ht, int *size)
{
    LYA_COUNT_T u;
    struct lyplg_ext *ext_plg;

    /* sized array */
    *size += CTXS_SIZED_ARRAY(exts);

    LYA_FOR(exts, u) {
        ctxs_exts(exts[u].exts, ht, size);

        /* substmts */
        *size += CTXS_SIZED_ARRAY(exts[u].substmts);

        /* compiled, substmts storage */
        if (exts[u].def->plugin_ref && (ext_plg = LYSC_GET_EXT_PLG(exts[u].def->plugin_ref)) && ext_plg->compiled_size) {
            *size += LY_CTXP_MEM_SIZE(ext_plg->compiled_size(&exts[u], ht));
        }
    }
}

static void
ctxs_prefixes(const struct lysc_prefix *prefixes, int *size)
{
    LYA_COUNT_T u;

    *size += CTXS_SIZED_ARRAY(prefixes);
    LYA_FOR(prefixes, u) {
        /* string not in the dictionary */
        if (prefixes[u].prefix) {
            *size += LY_CTXP_MEM_SIZE(strlen(prefixes[u].prefix) + 1);
        }
    }
}

static void
ctxs_expr(const struct lyxp_expr *exp, int *size)
{
    uint32_t i, j;

    *size += LY_CTXP_MEM_SIZE(sizeof *exp);

    *size += LY_CTXP_MEM_SIZE(strlen(exp->expr) + 1);
    *size += LY_CTXP_MEM_SIZE(exp->used * sizeof *exp->tokens);
    *size += LY_CTXP_MEM_SIZE(exp->used * sizeof *exp->tok_pos);
    *size += LY_CTXP_MEM_SIZE(exp->used * sizeof *exp->tok_len);
    *size += LY_CTXP_MEM_SIZE(exp->used * sizeof *exp->repeat);
    for (i = 0; i < exp->used; ++i) {
        if (!exp->repeat[i]) {
            continue;
        }

        for (j = 0; exp->repeat[i][j]; ++j) {}
        *size += LY_CTXP_MEM_SIZE((j + 1) * sizeof **exp->repeat);
    }
}

static void
ctxs_musts(const struct lysc_must *musts, struct ly_ht *ht, int *size)
{
    LYA_COUNT_T u;

    *size += CTXS_SIZED_ARRAY(musts);
    LYA_FOR(musts, u) {
        ctxs_expr(musts[u].cond, size);
        ctxs_prefixes(musts[u].prefixes, size);
        ctxs_exts(musts[u].exts, ht, size);
    }
}

static void
ctxs_when(const struct lysc_when *when, struct ly_ht *ht, int *size)
{
    uint32_t hash;

    /* ht check, make sure the structure is stored only once */
    hash = lyht_hash((const char *)&when, sizeof when);
    if (lyht_insert(ht, &when, hash, NULL) == LY_EEXIST) {
        return;
    }

    *size += LY_CTXP_MEM_SIZE(sizeof *when);

    ctxs_expr(when->cond, size);
    ctxs_prefixes(when->prefixes, size);
    ctxs_exts(when->exts, ht, size);
}

static void
ctxs_whens(const struct lysc_when **whens, struct ly_ht *ht, int *size)
{
    LYA_COUNT_T u;

    *size += CTXS_SIZED_ARRAY(whens);
    LYA_FOR(whens, u) {
        ctxs_when(whens[u], ht, size);
    }
}

static void
ctxs_range(const struct lysc_range *range, struct ly_ht *ht, int *size)
{
    if (!range) {
        return;
    }

    *size += LY_CTXP_MEM_SIZE(sizeof *range);

    *size += CTXS_SIZED_ARRAY(range->parts);
    ctxs_exts(range->exts, ht, size);
}

static void
ctxs_patterns(const struct lysc_pattern **patterns, struct ly_ht *ht, int *size)
{
    uint32_t hash;
    LYA_COUNT_T u;

    *size += CTXS_SIZED_ARRAY(patterns);
    LYA_FOR(patterns, u) {
        /* ht check, make sure the structure is stored only once */
        hash = lyht_hash((const char *)&patterns[u], sizeof patterns[u]);
        if (lyht_insert(ht, (void *)patterns[u], hash, NULL) == LY_EEXIST) {
            continue;
        }

        *size += LY_CTXP_MEM_SIZE(sizeof *patterns[u]);
        ctxs_exts(patterns[u]->exts, ht, size);
    }
}

static void
ctxs_enums(const struct lysc_type_bitenum_item *enums, struct ly_ht *ht, int *size)
{
    LYA_COUNT_T u;

    *size += CTXS_SIZED_ARRAY(enums);
    LYA_FOR(enums, u) {
        ctxs_exts(enums[u].exts, ht, size);
    }
}

static void
ctxs_type(const struct lysc_type *type, struct ly_ht *ht, int *size)
{
    uint32_t hash;
    const struct lysc_type_num *type_num;
    const struct lysc_type_dec *type_dec;
    const struct lysc_type_str *type_str;
    const struct lysc_type_enum *type_enum_bits;
    const struct lysc_type_leafref *type_lref;
    const struct lysc_type_identityref *type_identref;
    const struct lysc_type_instanceid *type_instid;
    const struct lysc_type_union *type_union;
    const struct lysc_type_bin *type_bin;
    LYA_COUNT_T u;

    /* ht check, make sure the structure is stored only once */
    hash = lyht_hash((const char *)&type, sizeof type);
    if (lyht_insert(ht, &type, hash, NULL) == LY_EEXIST) {
        return;
    }

    /* common members */
    ctxs_exts(type->exts, ht, size);

    switch (type->basetype) {
    case LY_TYPE_BINARY:
        type_bin = (const struct lysc_type_bin *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_bin);

        ctxs_range(type_bin->length, ht, size);
        break;
    case LY_TYPE_UINT8:
    case LY_TYPE_UINT16:
    case LY_TYPE_UINT32:
    case LY_TYPE_UINT64:
    case LY_TYPE_INT8:
    case LY_TYPE_INT16:
    case LY_TYPE_INT32:
    case LY_TYPE_INT64:
        type_num = (const struct lysc_type_num *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_num);

        ctxs_range(type_num->range, ht, size);
        break;
    case LY_TYPE_STRING:
        type_str = (const struct lysc_type_str *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_str);

        ctxs_range(type_str->length, ht, size);
        ctxs_patterns((const struct lysc_pattern **)type_str->patterns, ht, size);
        break;
    case LY_TYPE_BITS:
    case LY_TYPE_ENUM:
        type_enum_bits = (const struct lysc_type_enum *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_enum_bits);

        ctxs_enums(type_enum_bits->enums, ht, size);
        break;
    case LY_TYPE_BOOL:
    case LY_TYPE_EMPTY:
        *size += LY_CTXP_MEM_SIZE(sizeof *type);
        break;
    case LY_TYPE_DEC64:
        type_dec = (const struct lysc_type_dec *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_dec);

        ctxs_range(type_dec->range, ht, size);
        break;
    case LY_TYPE_IDENT:
        type_identref = (const struct lysc_type_identityref *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_identref);

        *size += CTXS_SIZED_ARRAY(type_identref->bases);
        break;
    case LY_TYPE_INST:
        type_instid = (const struct lysc_type_instanceid *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_instid);
        break;
    case LY_TYPE_LEAFREF:
        type_lref = (const struct lysc_type_leafref *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_lref);

        ctxs_expr(type_lref->path, size);
        ctxs_prefixes(type_lref->prefixes, size);
        ctxs_type(type_lref->realtype, ht, size);
        break;
    case LY_TYPE_UNION:
        type_union = (const struct lysc_type_union *)type;
        *size += LY_CTXP_MEM_SIZE(sizeof *type_union);

        *size += CTXS_SIZED_ARRAY(type_union->types);
        LYA_FOR(type_union->types, u) {
            ctxs_type(type_union->types[u], ht, size);
        }
        break;
    case LY_TYPE_UNKNOWN:
        LOGINT(NULL);
        break;
    }
}

static void
ctxs_node(const struct lysc_node *node, struct ly_ht *ht, int *size)
{
    const struct lysc_node_container *cont;
    const struct lysc_node_choice *choic;
    const struct lysc_node_leaf *leaf;
    const struct lysc_node_leaflist *llist;
    const struct lysc_node_list *list;
    const struct lysc_node_anydata *any;
    const struct lysc_node_case *cas;
    const struct lysc_node_action *act;
    const struct lysc_node_action_inout *inout;
    const struct lysc_node_notif *notif;
    const struct lysc_node *child;
    LYA_COUNT_T u;

    /* common members */
    ctxs_exts(node->exts, ht, size);

    switch (node->nodetype) {
    case LYS_CONTAINER:
        cont = (const struct lysc_node_container *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *cont);

        LY_LIST_FOR(cont->child, child) {
            ctxs_node(child, ht, size);
        }
        ctxs_musts(cont->musts, ht, size);
        ctxs_whens((const struct lysc_when **)cont->when, ht, size);
        LY_LIST_FOR((const struct lysc_node *)cont->actions, child) {
            ctxs_node(child, ht, size);
        }
        LY_LIST_FOR((const struct lysc_node *)cont->notifs, child) {
            ctxs_node(child, ht, size);
        }
        break;
    case LYS_CHOICE:
        choic = (const struct lysc_node_choice *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *choic);

        LY_LIST_FOR((const struct lysc_node *)choic->cases, child) {
            ctxs_node(child, ht, size);
        }
        ctxs_whens((const struct lysc_when **)choic->when, ht, size);
        break;
    case LYS_LEAF:
        leaf = (const struct lysc_node_leaf *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *leaf);

        ctxs_musts(leaf->musts, ht, size);
        ctxs_whens((const struct lysc_when **)leaf->when, ht, size);
        ctxs_type(leaf->type, ht, size);
        ctxs_prefixes(leaf->dflt.prefixes, size);
        break;
    case LYS_LEAFLIST:
        llist = (const struct lysc_node_leaflist *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *llist);

        ctxs_musts(llist->musts, ht, size);
        ctxs_whens((const struct lysc_when **)llist->when, ht, size);
        ctxs_type(llist->type, ht, size);
        *size += CTXS_SIZED_ARRAY(llist->dflts);
        LYA_FOR(llist->dflts, u) {
            ctxs_prefixes(llist->dflts[u].prefixes, size);
        }
        break;
    case LYS_LIST:
        list = (const struct lysc_node_list *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *list);

        LY_LIST_FOR(list->child, child) {
            ctxs_node(child, ht, size);
        }
        ctxs_musts(list->musts, ht, size);
        ctxs_whens((const struct lysc_when **)list->when, ht, size);
        LY_LIST_FOR((const struct lysc_node *)list->actions, child) {
            ctxs_node(child, ht, size);
        }
        LY_LIST_FOR((const struct lysc_node *)list->notifs, child) {
            ctxs_node(child, ht, size);
        }
        *size += CTXS_SIZED_ARRAY(list->uniques);
        LYA_FOR(list->uniques, u) {
            *size += LY_CTXP_MEM_SIZE(sizeof(LYA_COUNT_T)) +
                    LY_CTXP_MEM_SIZE(LYA_COUNT(list->uniques[u]) * sizeof **list->uniques);
        }
        break;
    case LYS_ANYXML:
    case LYS_ANYDATA:
        any = (const struct lysc_node_anydata *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *any);

        ctxs_musts(any->musts, ht, size);
        ctxs_whens((const struct lysc_when **)any->when, ht, size);
        break;
    case LYS_CASE:
        cas = (const struct lysc_node_case *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *cas);

        LY_LIST_FOR(cas->child, child) {
            ctxs_node(child, ht, size);
        }
        ctxs_whens((const struct lysc_when **)cas->when, ht, size);
        break;
    case LYS_RPC:
    case LYS_ACTION:
        act = (const struct lysc_node_action *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *act);

        ctxs_whens((const struct lysc_when **)act->when, ht, size);
        ctxs_node((struct lysc_node *)&act->input, ht, size);
        ctxs_node((struct lysc_node *)&act->output, ht, size);
        break;
    case LYS_INPUT:
    case LYS_OUTPUT:
        inout = (const struct lysc_node_action_inout *)node;
        /* node a member of rpc/action */

        LY_LIST_FOR(inout->child, child) {
            ctxs_node(child, ht, size);
        }
        ctxs_musts(inout->musts, ht, size);
        break;
    case LYS_NOTIF:
        notif = (const struct lysc_node_notif *)node;
        *size += LY_CTXP_MEM_SIZE(sizeof *notif);

        LY_LIST_FOR(notif->child, child) {
            ctxs_node(child, ht, size);
        }
        ctxs_musts(notif->musts, ht, size);
        ctxs_whens((const struct lysc_when **)notif->when, ht, size);
        break;
    default:
        LOGINT(NULL);
        break;
    }
}

static void
ctxs_compiled(const struct lysc_module *compiled, struct ly_ht *ht, int *size)
{
    const struct lysc_node *node;

    if (!compiled) {
        return;
    }

    /* compiled module */
    *size += LY_CTXP_MEM_SIZE(sizeof *compiled);

    /* ending NULL is not in the count */
    if (compiled->features) {
        *size += LY_CTXP_MEM_SIZE(sizeof(LYA_COUNT_T));
        *size += LY_CTXP_MEM_SIZE((LYA_COUNT(compiled->features) + 1) * sizeof *compiled->features);
    }
    LY_LIST_FOR(compiled->data, node) {
        ctxs_node(node, ht, size);
    }
    LY_LIST_FOR((const struct lysc_node *)compiled->rpcs, node) {
        ctxs_node(node, ht, size);
    }
    LY_LIST_FOR((const struct lysc_node *)compiled->notifs, node) {
        ctxs_node(node, ht, size);
    }
    ctxs_exts(compiled->exts, ht, size);
}

static void
ctxs_extensions(const struct lysc_ext *extensions, struct ly_ht *ht, int *size)
{
    LYA_COUNT_T u;

    /* sized array */
    *size += CTXS_SIZED_ARRAY(extensions);

    LYA_FOR(extensions, u) {
        ctxs_exts(extensions[u].exts, ht, size);
    }
}

static void
ctxs_identities(const struct lysc_ident *identities, struct ly_ht *ht, int *size)
{
    LYA_COUNT_T u;

    /* sized array */
    *size += CTXS_SIZED_ARRAY(identities);

    LYA_FOR(identities, u) {
        *size += CTXS_SIZED_ARRAY(identities[u].derived);
        ctxs_exts(identities[u].exts, ht, size);
    }
}

static void
ctxs_module(const struct lys_module *mod, struct ly_ht *ht, int *size)
{
    /* module */
    *size += LY_CTXP_MEM_SIZE(sizeof *mod);

    /* compiled module */
    ctxs_compiled(mod->compiled, ht, size);

    /* extensions, identities, submodules */
    ctxs_extensions(mod->extensions, ht, size);
    ctxs_identities(mod->identities, ht, size);
    *size += CTXS_SIZED_ARRAY(mod->submodules);

    /* augmented_by, deviated_by */
    *size += CTXS_SIZED_ARRAY(mod->augmented_by);
    *size += CTXS_SIZED_ARRAY(mod->deviated_by);
}

void
ly_ctxp_context_size(const struct ly_ctx *ctx, struct ly_ht *ref_ht, int *size)
{
    uint32_t i;
    const struct lys_module *mod;

    /* context */
    *size += LY_CTXP_MEM_SIZE(sizeof *ctx);

    /* all the strings in the dictionary */
    ctxs_dict_strings(ctx->dict.hash_tab, size);

    /* module set */
    *size += LY_CTXP_MEM_SIZE(ctx->modules.count * sizeof ctx->modules.objs);
    for (i = 0; i < ctx->modules.count; ++i) {
        mod = ctx->modules.objs[i];

        /* modules */
        ctxs_module(mod, ref_ht, size);
    }
}

int
ly_ctxp_ext_stmts_storage_size(const struct lysc_ext_substmt *substmts, struct ly_ht *ref_ht)
{
    LYA_COUNT_T u;
    int size = 0;
    uint32_t hash;
    const struct lysc_node *node;

    LYA_FOR(substmts, u) {
        if (!substmts[u].storage_p) {
            /* nothing is compiled */
            continue;
        }

        switch (substmts[u].stmt) {
        case LY_STMT_NOTIFICATION:
        case LY_STMT_INPUT:
        case LY_STMT_OUTPUT:
        case LY_STMT_ACTION:
        case LY_STMT_RPC:
        case LY_STMT_ANYDATA:
        case LY_STMT_ANYXML:
        case LY_STMT_CASE:
        case LY_STMT_CHOICE:
        case LY_STMT_CONTAINER:
        case LY_STMT_LEAF:
        case LY_STMT_LEAF_LIST:
        case LY_STMT_LIST:
        case LY_STMT_USES:
            node = *(const struct lysc_node **)substmts[u].storage_p;

            /* ht check, make sure the node list is stored only once */
            hash = lyht_hash((const char *)&node, sizeof node);
            if (lyht_insert(ref_ht, &node, hash, NULL) == LY_EEXIST) {
                break;
            }

            LY_LIST_FOR(node, node) {
                ctxs_node(node, ref_ht, &size);
            }
            break;
        case LY_STMT_ARGUMENT:
        case LY_STMT_CONTACT:
        case LY_STMT_DESCRIPTION:
        case LY_STMT_ERROR_APP_TAG:
        case LY_STMT_ERROR_MESSAGE:
        case LY_STMT_KEY:
        case LY_STMT_MODIFIER:
        case LY_STMT_NAMESPACE:
        case LY_STMT_ORGANIZATION:
        case LY_STMT_PRESENCE:
        case LY_STMT_REFERENCE:
        case LY_STMT_UNITS:
            /* string, in the dictionary */
            break;
        case LY_STMT_BIT:
        case LY_STMT_ENUM:
            ctxs_enums(*substmts[u].storage_p, ref_ht, &size);
            break;
        case LY_STMT_CONFIG:
        case LY_STMT_MANDATORY:
        case LY_STMT_ORDERED_BY:
        case LY_STMT_STATUS:
        case LY_STMT_FRACTION_DIGITS:
        case LY_STMT_REQUIRE_INSTANCE:
        case LY_STMT_MAX_ELEMENTS:
        case LY_STMT_MIN_ELEMENTS:
        case LY_STMT_POSITION:
        case LY_STMT_VALUE:
            /* number stored directly */
            break;
        case LY_STMT_EXTENSION_INSTANCE:
            ctxs_exts(*substmts[u].storage_p, ref_ht, &size);
            break;
        case LY_STMT_IDENTITY:
            ctxs_identities(*substmts[u].storage_p, ref_ht, &size);
            break;
        case LY_STMT_LENGTH:
        case LY_STMT_RANGE:
            ctxs_range(*substmts[u].storage_p, ref_ht, &size);
            break;
        case LY_STMT_MUST:
            ctxs_musts(*substmts[u].storage_p, ref_ht, &size);
            break;
        case LY_STMT_PATTERN:
            ctxs_patterns(*substmts[u].storage_p, ref_ht, &size);
            break;
        case LY_STMT_TYPE:
            ctxs_type(*substmts[u].storage_p, ref_ht, &size);
            break;
        case LY_STMT_WHEN:
            ctxs_when(*substmts[u].storage_p, ref_ht, &size);
            break;
        case LY_STMT_IF_FEATURE:
            /* not compiled, but can be a substatement */
            break;
        case LY_STMT_NONE:
        case LY_STMT_AUGMENT:
        case LY_STMT_GROUPING:
        case LY_STMT_BASE:
        case LY_STMT_BELONGS_TO:
        case LY_STMT_DEFAULT:
        case LY_STMT_DEVIATE:
        case LY_STMT_DEVIATION:
        case LY_STMT_EXTENSION:
        case LY_STMT_FEATURE:
        case LY_STMT_IMPORT:
        case LY_STMT_INCLUDE:
        case LY_STMT_MODULE:
        case LY_STMT_PATH:
        case LY_STMT_PREFIX:
        case LY_STMT_REFINE:
        case LY_STMT_REVISION:
        case LY_STMT_REVISION_DATE:
        case LY_STMT_SUBMODULE:
        case LY_STMT_TYPEDEF:
        case LY_STMT_UNIQUE:
        case LY_STMT_YANG_VERSION:
        case LY_STMT_YIN_ELEMENT:
        case LY_STMT_SYNTAX_SEMICOLON:
        case LY_STMT_SYNTAX_LEFT_BRACE:
        case LY_STMT_SYNTAX_RIGHT_BRACE:
        case LY_STMT_ARG_TEXT:
        case LY_STMT_ARG_VALUE:
            /* not compiled, unreachable */
            LOGINT(NULL);
            size = -1;
            goto cleanup;
        }
    }

cleanup:
    return size;
}

void *
ly_ctxp_alloc(uint32_t size, struct ly_ctxp_ctx *pc, void **ptr)
{
    void *trg = NULL;

    /* chunk starts at the current address */
    if (ptr) {
        *ptr = pc->mem;

        /* remember to move at the end */
        if (pc->addr_off) {
            ly_set_add(pc->ptr_set, ptr, 1, NULL);
        }
    } else {
        trg = pc->mem;
    }

    /* move after the used memory and align it */
    pc->mem = (char *)pc->mem + LY_CTXP_MEM_SIZE(size);

    /* return NULL or the target pointer */
    return trg;
}

/**
 * @brief Write a serialized data chunk to the mapped memory.
 *
 * @param[in] src Source data to read from.
 * @param[in] size Real size of the data to write.
 * @param[in,out] pc Context for printing YANG context.
 * @param[out] ptr Allocated data chunk, stored in @p pc->ptr_set and must be address of a pointer to the printed context.
 * @return Allocated data chunk, use if @p ptr is NULL and is not stored in @p pc->ptr_set.
 */
static void *
ctxp_write(const void *src, uint32_t size, struct ly_ctxp_ctx *pc, void **ptr)
{
    void *trg;

    /* alloc memory */
    trg = ly_ctxp_alloc(size, pc, ptr);

    /* write the data */
    if (ptr) {
        memcpy(*ptr, src, size);
    } else {
        memcpy(trg, src, size);
    }

    /* return NULL or the target pointer */
    return trg;
}

void
ly_ctxp_ref_ht_get(const void *orig_addr, ly_bool ignore_not_found, struct ly_ctxp_ctx *pc, void **ptr)
{
    struct ctxp_ht_ref val = {0}, *val_p;
    uint32_t hash;

    *ptr = NULL;

    if (!orig_addr) {
        return;
    }

    val.orig_addr = orig_addr;
    hash = lyht_hash((const char *)&orig_addr, sizeof orig_addr);

    /* try to find the orig_addr */
    if (lyht_find(pc->ref_ht, &val, hash, (void **)&val_p) == LY_ENOTFOUND) {
        if (!ignore_not_found) {
            assert(0);
            LOGINT(NULL);
        }
    } else {
        *ptr = (void *)val_p->ctx_addr;

        /* remember to move at the end */
        if (pc->addr_off) {
            ly_set_add(pc->ptr_set, ptr, 1, NULL);
        }
    }
}

LY_ERR
ly_ctxp_ref_ht_add(const void *orig_addr, const void *ctx_addr, struct ly_ht *ref_ht)
{
    struct ctxp_ht_ref val;
    uint32_t hash;

    val.orig_addr = orig_addr;
    val.ctx_addr = ctx_addr;
    hash = lyht_hash((const char *)&orig_addr, sizeof orig_addr);

    /* insert the value */
    return lyht_insert(ref_ht, &val, hash, NULL);
}

/**
 * @brief Assign a reference in the original context to a structure in the printed context.
 *
 * @param[in] orig_addr Address of the structure to assign.
 * @param[in,out] pc Context for printing YANG context.
 * @param[out] ptr Pointer to the reference to assign.
 */
static void
ly_ctxp_orig_ref_add(const void *orig_addr, struct ly_ctxp_ctx *pc, void **ptr)
{
    /* set the original address */
    *ptr = (void *)orig_addr;

    /* remember to replace it at the end */
    ly_set_add(pc->ref_set, ptr, 1, NULL);
}

void
ly_ctxp_ptr_ref_add(const void *ctx_addr, struct ly_ctxp_ctx *pc, void **ptr)
{
    /* set the context address (reference) */
    *ptr = (void *)ctx_addr;

    /* remember to move at the end */
    if (pc->addr_off) {
        ly_set_add(pc->ptr_set, ptr, 1, NULL);
    }
}

static void
ctxp_set(const struct ly_set *orig_set, struct ly_set *set, struct ly_ctxp_ctx *pc)
{
    set->size = orig_set->count;
    set->count = orig_set->count;
    ctxp_write(orig_set->objs, set->count * sizeof set->objs, pc, (void **)&set->objs);
}

static void
ctxp_dict_strings(const struct ly_ht *orig_dict, struct ly_ctxp_ctx *pc)
{
    struct ly_ht_rec *rec;
    struct ly_dict_rec *dict_rec;
    int len;
    void *orig_str;
    char *str;

    LYHT_ITER_ALL_RECS(orig_dict, rec) {
        dict_rec = (struct ly_dict_rec *)&rec->val;

        /* strings */
        len = strlen(dict_rec->value) + 1;
        orig_str = dict_rec->value;
        str = ctxp_write(orig_str, len, pc, NULL);

        /* shared */
        ly_ctxp_ref_ht_add(orig_str, str, pc->ref_ht);
    }
}

static void
ctxp_ext(const struct lysc_ext_instance *orig_ext, struct lysc_ext_instance *ext, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;
    struct lyplg_ext *ext_plg;

    if (orig_ext->exts) {
        /* may be referenced in the parent */
        ly_ctxp_ref_ht_add(orig_ext, ext, pc->ref_ht);
    }

    /* def, argument, module, only a reference */
    ly_ctxp_orig_ref_add(orig_ext->def, pc, (void **)&ext->def);
    ly_ctxp_ref_ht_get(orig_ext->argument, 0, pc, (void **)&ext->argument);
    ly_ctxp_ref_ht_get(orig_ext->module, 0, pc, (void **)&ext->module);

    /* exts */
    CTXP_SIZED_ARRAY(orig_ext->exts, ext->exts, pc);
    LYA_FOR(orig_ext->exts, u) {
        ctxp_ext(&orig_ext->exts[u], &ext->exts[u], pc);
    }

    /* parent, only a reference */
    ext->parent = orig_ext->parent;
    ly_set_add(pc->ref_set, &ext->parent, 1, NULL);
    ext->parent_stmt = orig_ext->parent_stmt;
    ext->parent_stmt_index = orig_ext->parent_stmt_index;

    /* substmts */
    CTXP_SIZED_ARRAY(orig_ext->substmts, ext->substmts, pc);
    LYA_FOR(orig_ext->substmts, u) {
        ext->substmts[u].stmt = orig_ext->substmts[u].stmt;
        ext->substmts[u].storage_p = NULL;
    }

    /* compiled, substmts storage, use the plugin */
    if (ext->def->plugin_ref && (ext_plg = LYSC_GET_EXT_PLG(ext->def->plugin_ref))->compiled_print) {
        ext_plg->compiled_print(orig_ext, ext, pc);
    } else {
        ext->compiled = NULL;
    }
}

static void
ctxp_expr(const struct lyxp_expr *orig_exp, struct lyxp_expr *exp, struct ly_ctxp_ctx *pc)
{
    uint32_t i, len;

    ctxp_write(orig_exp->expr, strlen(orig_exp->expr) + 1, pc, (void **)&exp->expr);
    ctxp_write(orig_exp->tokens, orig_exp->used * sizeof *exp->tokens, pc, (void **)&exp->tokens);
    ctxp_write(orig_exp->tok_pos, orig_exp->used * sizeof *exp->tok_pos, pc, (void **)&exp->tok_pos);
    ctxp_write(orig_exp->tok_len, orig_exp->used * sizeof *exp->tok_len, pc, (void **)&exp->tok_len);

    ctxp_write(orig_exp->repeat, orig_exp->used * sizeof *exp->repeat, pc, (void **)&exp->repeat);
    for (i = 0; i < orig_exp->used; ++i) {
        if (orig_exp->repeat[i]) {
            for (len = 0; orig_exp->repeat[i][len]; ++len) {}
            ++len;

            ctxp_write(orig_exp->repeat[i], len * sizeof **exp->repeat, pc, (void **)&exp->repeat[i]);
        }
    }

    exp->used = orig_exp->used;
    exp->size = orig_exp->used;
}

static void
ctxp_prefix(const struct lysc_prefix *orig_prefix, struct lysc_prefix *prefix, struct ly_ctxp_ctx *pc)
{
    if (orig_prefix->prefix) {
        ctxp_write(orig_prefix->prefix, strlen(orig_prefix->prefix) + 1, pc, (void **)&prefix->prefix);
    } else {
        prefix->prefix = NULL;
    }

    ly_ctxp_orig_ref_add(orig_prefix->mod, pc, (void **)&prefix->mod);
}

static void
ctxp_must(const struct lysc_must *orig_must, struct lysc_must *must, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;

    if (orig_must->exts) {
        /* may be referenced in the parent */
        ly_ctxp_ref_ht_add(orig_must, must, pc->ref_ht);
    }

    ly_ctxp_alloc(sizeof *must->cond, pc, (void **)&must->cond);
    ctxp_expr(orig_must->cond, must->cond, pc);

    CTXP_SIZED_ARRAY(orig_must->prefixes, must->prefixes, pc);
    LYA_FOR(orig_must->prefixes, u) {
        ctxp_prefix(&orig_must->prefixes[u], &must->prefixes[u], pc);
    }

    ly_ctxp_ref_ht_get(orig_must->dsc, 0, pc, (void **)&must->dsc);
    ly_ctxp_ref_ht_get(orig_must->ref, 0, pc, (void **)&must->ref);
    ly_ctxp_ref_ht_get(orig_must->emsg, 0, pc, (void **)&must->emsg);
    ly_ctxp_ref_ht_get(orig_must->eapptag, 0, pc, (void **)&must->eapptag);

    CTXP_SIZED_ARRAY(orig_must->exts, must->exts, pc);
    LYA_FOR(orig_must->exts, u) {
        ctxp_ext(&orig_must->exts[u], &must->exts[u], pc);
    }
}

static void
ctxp_when(const struct lysc_when *orig_when, struct lysc_when **when, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;
    struct lysc_when *w;

    /* may have already been printed */
    ly_ctxp_ref_ht_get(orig_when, 1, pc, (void **)when);
    if (*when) {
        return;
    }

    ly_ctxp_alloc(sizeof *w, pc, (void **)when);
    w = *when;

    if (orig_when->exts) {
        /* may be referenced in the parent */
        ly_ctxp_ref_ht_add(orig_when, w, pc->ref_ht);
    }

    ly_ctxp_alloc(sizeof *w->cond, pc, (void **)&w->cond);
    ctxp_expr(orig_when->cond, w->cond, pc);

    ly_ctxp_ref_ht_get(orig_when->context, 0, pc, (void **)&w->context);
    CTXP_SIZED_ARRAY(orig_when->prefixes, w->prefixes, pc);
    LYA_FOR(orig_when->prefixes, u) {
        ctxp_prefix(&orig_when->prefixes[u], &w->prefixes[u], pc);
    }

    ly_ctxp_ref_ht_get(orig_when->dsc, 0, pc, (void **)&w->dsc);
    ly_ctxp_ref_ht_get(orig_when->ref, 0, pc, (void **)&w->ref);

    CTXP_SIZED_ARRAY(orig_when->exts, w->exts, pc);
    LYA_FOR(orig_when->exts, u) {
        ctxp_ext(&orig_when->exts[u], &w->exts[u], pc);
    }

    w->refcount = orig_when->refcount;
    w->flags = orig_when->flags;

    /* shared */
    ly_ctxp_ref_ht_add(orig_when, w, pc->ref_ht);
}

static void
ctxp_children(const struct lysc_node *orig_child, struct lysc_node **child, struct ly_ctxp_ctx *pc)
{
    struct lysc_node *ch;
    int node_size;

    *child = NULL;

    LY_LIST_FOR(orig_child, orig_child) {
        switch (orig_child->nodetype) {
        case LYS_CONTAINER:
            node_size = sizeof(struct lysc_node_container);
            break;
        case LYS_CHOICE:
            node_size = sizeof(struct lysc_node_choice);
            break;
        case LYS_LEAF:
            node_size = sizeof(struct lysc_node_leaf);
            break;
        case LYS_LEAFLIST:
            node_size = sizeof(struct lysc_node_leaflist);
            break;
        case LYS_LIST:
            node_size = sizeof(struct lysc_node_list);
            break;
        case LYS_ANYXML:
        case LYS_ANYDATA:
            node_size = sizeof(struct lysc_node_anydata);
            break;
        case LYS_CASE:
            node_size = sizeof(struct lysc_node_case);
            break;
        case LYS_RPC:
        case LYS_ACTION:
            node_size = sizeof(struct lysc_node_action);
            break;
        case LYS_NOTIF:
            node_size = sizeof(struct lysc_node_notif);
            break;
        default:
            LOGINT(NULL);
            return;
        }

        if (!*child) {
            ly_ctxp_alloc(node_size, pc, (void **)child);
            ch = *child;
        } else {
            ch = ly_ctxp_alloc(node_size, pc, NULL);
        }

        /* referenced by pointers */
        ly_ctxp_ref_ht_add(orig_child, ch, pc->ref_ht);
        ctxp_node(orig_child, ch, pc);
    }
}

static void
ctxp_range(const struct lysc_range *orig_range, struct lysc_range *range, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;

    if (orig_range->exts) {
        /* may be referenced in the parent */
        ly_ctxp_ref_ht_add(orig_range, range, pc->ref_ht);
    }

    CTXP_SIZED_ARRAY(orig_range->parts, range->parts, pc);
    LYA_FOR(orig_range->parts, u) {
        range->parts[u].min_64 = orig_range->parts[u].min_64;
        range->parts[u].max_64 = orig_range->parts[u].max_64;
    }

    ly_ctxp_ref_ht_get(orig_range->dsc, 0, pc, (void **)&range->dsc);
    ly_ctxp_ref_ht_get(orig_range->ref, 0, pc, (void **)&range->ref);
    ly_ctxp_ref_ht_get(orig_range->emsg, 0, pc, (void **)&range->emsg);
    ly_ctxp_ref_ht_get(orig_range->eapptag, 0, pc, (void **)&range->eapptag);

    CTXP_SIZED_ARRAY(orig_range->exts, range->exts, pc);
    LYA_FOR(orig_range->exts, u) {
        ctxp_ext(&orig_range->exts[u], &range->exts[u], pc);
    }
}

static void
ctxp_pattern(const struct lysc_pattern *orig_pattern, struct lysc_pattern **pattern, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;
    struct lysc_pattern *p;

    /* may have already been printed */
    ly_ctxp_ref_ht_get(orig_pattern, 1, pc, (void **)pattern);
    if (*pattern) {
        return;
    }

    ly_ctxp_alloc(sizeof *p, pc, (void **)pattern);
    p = *pattern;

    if (orig_pattern->exts) {
        /* may be referenced in the parent */
        ly_ctxp_ref_ht_add(orig_pattern, p, pc->ref_ht);
    }

    ly_ctxp_ref_ht_get(orig_pattern->expr, 0, pc, (void **)&p->expr);

    ly_ctxp_ref_ht_get(orig_pattern->dsc, 0, pc, (void **)&p->dsc);
    ly_ctxp_ref_ht_get(orig_pattern->ref, 0, pc, (void **)&p->ref);
    ly_ctxp_ref_ht_get(orig_pattern->emsg, 0, pc, (void **)&p->emsg);
    ly_ctxp_ref_ht_get(orig_pattern->eapptag, 0, pc, (void **)&p->eapptag);

    CTXP_SIZED_ARRAY(orig_pattern->exts, p->exts, pc);
    LYA_FOR(orig_pattern->exts, u) {
        ctxp_ext(&orig_pattern->exts[u], &p->exts[u], pc);
    }

    p->inverted = orig_pattern->inverted;
    p->format = orig_pattern->format;
    p->refcount = orig_pattern->refcount;

    /* shared */
    ly_ctxp_ref_ht_add(orig_pattern, p, pc->ref_ht);
}

static void
ctxp_enum(const struct lysc_type_bitenum_item *orig_enum, struct lysc_type_bitenum_item *en, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;

    if (orig_enum->exts) {
        /* may be referenced in the parent */
        ly_ctxp_ref_ht_add(orig_enum, en, pc->ref_ht);
    }

    ly_ctxp_ref_ht_get(orig_enum->name, 0, pc, (void **)&en->name);
    ly_ctxp_ref_ht_get(orig_enum->dsc, 0, pc, (void **)&en->dsc);
    ly_ctxp_ref_ht_get(orig_enum->ref, 0, pc, (void **)&en->ref);

    CTXP_SIZED_ARRAY(orig_enum->exts, en->exts, pc);
    LYA_FOR(orig_enum->exts, u) {
        ctxp_ext(&orig_enum->exts[u], &en->exts[u], pc);
    }

    en->value = orig_enum->value;
    en->flags = orig_enum->flags;
}

static void
ctxp_type(const struct lysc_type *orig_type, struct lysc_type **type, struct ly_ctxp_ctx *pc)
{
    struct lysc_type *t;
    const struct lysc_type_num *orig_type_num;
    struct lysc_type_num *t_num;
    const struct lysc_type_dec *orig_type_dec;
    struct lysc_type_dec *t_dec;
    const struct lysc_type_str *orig_type_str;
    struct lysc_type_str *t_str;
    const struct lysc_type_enum *orig_type_enum_bits;
    struct lysc_type_enum *t_enum_bits;
    const struct lysc_type_leafref *orig_type_lref;
    struct lysc_type_leafref *t_lref;
    const struct lysc_type_identityref *orig_type_identref;
    struct lysc_type_identityref *t_identref;
    const struct lysc_type_instanceid *orig_type_instid;
    struct lysc_type_instanceid *t_instid;
    const struct lysc_type_union *orig_type_union;
    struct lysc_type_union *t_union;
    const struct lysc_type_bin *orig_type_bin;
    struct lysc_type_bin *t_bin;
    LYA_COUNT_T u;

    /* may have already been printed */
    ly_ctxp_ref_ht_get(orig_type, 1, pc, (void **)type);
    if (*type) {
        return;
    }

    switch (orig_type->basetype) {
    case LY_TYPE_BINARY:
        orig_type_bin = (const struct lysc_type_bin *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_bin, pc, (void **)type);
        t_bin = (void *)*type;

        CTXP_OPTIONAL_STRUCT(ctxp_range, orig_type_bin->length, t_bin->length, pc);
        break;
    case LY_TYPE_UINT8:
    case LY_TYPE_UINT16:
    case LY_TYPE_UINT32:
    case LY_TYPE_UINT64:
    case LY_TYPE_INT8:
    case LY_TYPE_INT16:
    case LY_TYPE_INT32:
    case LY_TYPE_INT64:
        orig_type_num = (const struct lysc_type_num *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_num, pc, (void **)type);
        t_num = (void *)*type;

        CTXP_OPTIONAL_STRUCT(ctxp_range, orig_type_num->range, t_num->range, pc);
        break;
    case LY_TYPE_STRING:
        orig_type_str = (const struct lysc_type_str *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_str, pc, (void **)type);
        t_str = (void *)*type;

        CTXP_OPTIONAL_STRUCT(ctxp_range, orig_type_str->length, t_str->length, pc);
        CTXP_SIZED_ARRAY(orig_type_str->patterns, t_str->patterns, pc);
        LYA_FOR(orig_type_str->patterns, u) {
            ctxp_pattern(orig_type_str->patterns[u], &t_str->patterns[u], pc);
        }
        break;
    case LY_TYPE_BITS:
    case LY_TYPE_ENUM:
        orig_type_enum_bits = (const struct lysc_type_enum *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_enum_bits, pc, (void **)type);
        t_enum_bits = (void *)*type;

        CTXP_SIZED_ARRAY(orig_type_enum_bits->enums, t_enum_bits->enums, pc);
        LYA_FOR(orig_type_enum_bits->enums, u) {
            ctxp_enum(&orig_type_enum_bits->enums[u], &t_enum_bits->enums[u], pc);
        }
        break;
    case LY_TYPE_BOOL:
    case LY_TYPE_EMPTY:
        /* no additional members */
        ly_ctxp_alloc(sizeof *orig_type, pc, (void **)type);
        break;
    case LY_TYPE_DEC64:
        orig_type_dec = (const struct lysc_type_dec *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_dec, pc, (void **)type);
        t_dec = (void *)*type;

        t_dec->fraction_digits = orig_type_dec->fraction_digits;
        CTXP_OPTIONAL_STRUCT(ctxp_range, orig_type_dec->range, t_dec->range, pc);
        break;
    case LY_TYPE_IDENT:
        orig_type_identref = (const struct lysc_type_identityref *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_identref, pc, (void **)type);
        t_identref = (void *)*type;

        CTXP_SIZED_ARRAY(orig_type_identref->bases, t_identref->bases, pc);
        LYA_FOR(orig_type_identref->bases, u) {
            /* reference */
            ly_ctxp_orig_ref_add(orig_type_identref->bases[u], pc, (void **)&t_identref->bases[u]);
        }
        break;
    case LY_TYPE_INST:
        orig_type_instid = (const struct lysc_type_instanceid *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_instid, pc, (void **)type);
        t_instid = (void *)*type;

        t_instid->require_instance = orig_type_instid->require_instance;
        break;
    case LY_TYPE_LEAFREF:
        orig_type_lref = (const struct lysc_type_leafref *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_lref, pc, (void **)type);
        t_lref = (void *)*type;

        ly_ctxp_alloc(sizeof *t_lref->path, pc, (void **)&t_lref->path);
        ctxp_expr(orig_type_lref->path, t_lref->path, pc);

        CTXP_SIZED_ARRAY(orig_type_lref->prefixes, t_lref->prefixes, pc);
        LYA_FOR(orig_type_lref->prefixes, u) {
            ctxp_prefix(&orig_type_lref->prefixes[u], &t_lref->prefixes[u], pc);
        }

        ctxp_type(orig_type_lref->realtype, &t_lref->realtype, pc);
        t_lref->require_instance = orig_type_lref->require_instance;
        break;
    case LY_TYPE_UNION:
        orig_type_union = (const struct lysc_type_union *)orig_type;
        ly_ctxp_alloc(sizeof *orig_type_union, pc, (void **)type);
        t_union = (void *)*type;

        CTXP_SIZED_ARRAY(orig_type_union->types, t_union->types, pc);
        LYA_FOR(orig_type_union->types, u) {
            ctxp_type(orig_type_union->types[u], &t_union->types[u], pc);
        }
        break;
    case LY_TYPE_UNKNOWN:
        LOGINT(NULL);
        return;
    }

    /* common members */
    t = *type;
    ly_ctxp_ref_ht_get(orig_type->name, 0, pc, (void **)&t->name);

    CTXP_SIZED_ARRAY(orig_type->exts, t->exts, pc);
    LYA_FOR(orig_type->exts, u) {
        ctxp_ext(&orig_type->exts[u], &t->exts[u], pc);
    }

    /* static structures in the shared library */
    t->plugin_ref = orig_type->plugin_ref;

    t->basetype = orig_type->basetype;
    t->refcount = orig_type->refcount;

    /* shared */
    ly_ctxp_ref_ht_add(orig_type, t, pc->ref_ht);
}

static void
ctxp_dflt(const struct lysc_value *orig_dflt, struct lysc_value *dflt, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;

    ly_ctxp_ref_ht_get(orig_dflt->str, 0, pc, (void **)&dflt->str);

    CTXP_SIZED_ARRAY(orig_dflt->prefixes, dflt->prefixes, pc);
    LYA_FOR(orig_dflt->prefixes, u) {
        ctxp_prefix(&orig_dflt->prefixes[u], &dflt->prefixes[u], pc);
    }
}

static void
ctxp_node(const struct lysc_node *orig_node, struct lysc_node *node, struct ly_ctxp_ctx *pc)
{
    const struct lysc_node_container *orig_cont;
    struct lysc_node_container *cont;
    const struct lysc_node_choice *orig_choic;
    struct lysc_node_choice *choic;
    const struct lysc_node_leaf *orig_leaf;
    struct lysc_node_leaf *leaf;
    const struct lysc_node_leaflist *orig_llist;
    struct lysc_node_leaflist *llist;
    const struct lysc_node_list *orig_list;
    struct lysc_node_list *list;
    const struct lysc_node_anydata *orig_any;
    struct lysc_node_anydata *any;
    const struct lysc_node_case *orig_cas;
    struct lysc_node_case *cas;
    const struct lysc_node_action *orig_act;
    struct lysc_node_action *act;
    const struct lysc_node_notif *orig_notif;
    struct lysc_node_notif *notif;
    LYA_COUNT_T u, v;

    /*
     * common members
     */
    node->nodetype = orig_node->nodetype;
    node->flags = orig_node->flags;
    memcpy(node->hash, orig_node->hash, sizeof node->hash);

    /* pointers, references */
    ly_ctxp_ref_ht_get(orig_node->module, 0, pc, (void **)&node->module);
    ly_ctxp_ref_ht_get(orig_node->parent, 0, pc, (void **)&node->parent);
    ly_ctxp_orig_ref_add(orig_node->next, pc, (void **)&node->next);
    ly_ctxp_orig_ref_add(orig_node->prev, pc, (void **)&node->prev);

    /* strings */
    ly_ctxp_ref_ht_get(orig_node->name, 0, pc, (void **)&node->name);
    ly_ctxp_ref_ht_get(orig_node->dsc, 0, pc, (void **)&node->dsc);
    ly_ctxp_ref_ht_get(orig_node->ref, 0, pc, (void **)&node->ref);

    /* exts */
    CTXP_SIZED_ARRAY(orig_node->exts, node->exts, pc);
    LYA_FOR(orig_node->exts, u) {
        ctxp_ext(&orig_node->exts[u], &node->exts[u], pc);
    }

    /* priv */
    node->priv = NULL;

    switch (orig_node->nodetype) {
    case LYS_CONTAINER:
        orig_cont = (const struct lysc_node_container *)orig_node;
        cont = (struct lysc_node_container *)node;

        /* children */
        ctxp_children(orig_cont->child, &cont->child, pc);

        /* musts */
        CTXP_SIZED_ARRAY(orig_cont->musts, cont->musts, pc);
        LYA_FOR(orig_cont->musts, u) {
            ctxp_must(&orig_cont->musts[u], &cont->musts[u], pc);
        }

        /* when */
        CTXP_SIZED_ARRAY(orig_cont->when, cont->when, pc);
        LYA_FOR(orig_cont->when, u) {
            ctxp_when(orig_cont->when[u], &cont->when[u], pc);
        }

        /* actions, notifs */
        ctxp_children((const struct lysc_node *)orig_cont->actions, (struct lysc_node **)&cont->actions, pc);
        ctxp_children((const struct lysc_node *)orig_cont->notifs, (struct lysc_node **)&cont->notifs, pc);
        break;
    case LYS_CHOICE:
        orig_choic = (const struct lysc_node_choice *)orig_node;
        choic = (struct lysc_node_choice *)node;

        /* cases */
        ctxp_children((const struct lysc_node *)orig_choic->cases, (struct lysc_node **)&choic->cases, pc);

        /* when */
        CTXP_SIZED_ARRAY(orig_choic->when, choic->when, pc);
        LYA_FOR(orig_choic->when, u) {
            ctxp_when(orig_choic->when[u], &choic->when[u], pc);
        }

        /* dflt */
        choic->dflt = orig_choic->dflt;
        ly_set_add(pc->ref_set, &choic->dflt, 1, NULL);
        break;
    case LYS_LEAF:
        orig_leaf = (const struct lysc_node_leaf *)orig_node;
        leaf = (struct lysc_node_leaf *)node;

        /* musts */
        CTXP_SIZED_ARRAY(orig_leaf->musts, leaf->musts, pc);
        LYA_FOR(orig_leaf->musts, u) {
            ctxp_must(&orig_leaf->musts[u], &leaf->musts[u], pc);
        }

        /* when */
        CTXP_SIZED_ARRAY(orig_leaf->when, leaf->when, pc);
        LYA_FOR(orig_leaf->when, u) {
            ctxp_when(orig_leaf->when[u], &leaf->when[u], pc);
        }

        /* type */
        ctxp_type(orig_leaf->type, &leaf->type, pc);

        /* units */
        ly_ctxp_ref_ht_get(orig_leaf->units, 0, pc, (void **)&leaf->units);

        /* dflt */
        ctxp_dflt(&orig_leaf->dflt, &leaf->dflt, pc);
        break;
    case LYS_LEAFLIST:
        orig_llist = (const struct lysc_node_leaflist *)orig_node;
        llist = (struct lysc_node_leaflist *)node;

        /* musts */
        CTXP_SIZED_ARRAY(orig_llist->musts, llist->musts, pc);
        LYA_FOR(orig_llist->musts, u) {
            ctxp_must(&orig_llist->musts[u], &llist->musts[u], pc);
        }

        /* when */
        CTXP_SIZED_ARRAY(orig_llist->when, llist->when, pc);
        LYA_FOR(orig_llist->when, u) {
            ctxp_when(orig_llist->when[u], &llist->when[u], pc);
        }

        /* type */
        ctxp_type(orig_llist->type, &llist->type, pc);

        /* units */
        ly_ctxp_ref_ht_get(orig_llist->units, 0, pc, (void **)&llist->units);

        /* dflts */
        CTXP_SIZED_ARRAY(orig_llist->dflts, llist->dflts, pc);
        LYA_FOR(orig_llist->dflts, u) {
            ctxp_dflt(&orig_llist->dflts[u], &llist->dflts[u], pc);
        }

        /* min, max */
        llist->min = orig_llist->min;
        llist->max = orig_llist->max;
        break;
    case LYS_LIST:
        orig_list = (const struct lysc_node_list *)orig_node;
        list = (struct lysc_node_list *)node;

        /* children */
        ctxp_children(orig_list->child, &list->child, pc);

        /* musts */
        CTXP_SIZED_ARRAY(orig_list->musts, list->musts, pc);
        LYA_FOR(orig_list->musts, u) {
            ctxp_must(&orig_list->musts[u], &list->musts[u], pc);
        }

        /* when */
        CTXP_SIZED_ARRAY(orig_list->when, list->when, pc);
        LYA_FOR(orig_list->when, u) {
            ctxp_when(orig_list->when[u], &list->when[u], pc);
        }

        /* actions, notifs */
        ctxp_children((const struct lysc_node *)orig_list->actions, (struct lysc_node **)&list->actions, pc);
        ctxp_children((const struct lysc_node *)orig_list->notifs, (struct lysc_node **)&list->notifs, pc);

        /* uniques */
        CTXP_SIZED_ARRAY(orig_list->uniques, list->uniques, pc);
        LYA_FOR(orig_list->uniques, u) {
            CTXP_SIZED_ARRAY(orig_list->uniques[u], list->uniques[u], pc);
            LYA_FOR(orig_list->uniques[u], v) {
                ly_ctxp_ref_ht_get(orig_list->uniques[u][v], 0, pc, (void **)&list->uniques[u][v]);
            }
        }

        /* min, max */
        list->min = orig_list->min;
        list->max = orig_list->max;
        break;
    case LYS_ANYXML:
    case LYS_ANYDATA:
        orig_any = (const struct lysc_node_anydata *)orig_node;
        any = (struct lysc_node_anydata *)node;

        /* musts */
        CTXP_SIZED_ARRAY(orig_any->musts, any->musts, pc);
        LYA_FOR(orig_any->musts, u) {
            ctxp_must(&orig_any->musts[u], &any->musts[u], pc);
        }

        /* when */
        CTXP_SIZED_ARRAY(orig_any->when, any->when, pc);
        LYA_FOR(orig_any->when, u) {
            ctxp_when(orig_any->when[u], &any->when[u], pc);
        }
        break;
    case LYS_CASE:
        orig_cas = (const struct lysc_node_case *)orig_node;
        cas = (struct lysc_node_case *)node;

        /* children */
        ctxp_children(orig_cas->child, &cas->child, pc);

        /* when */
        CTXP_SIZED_ARRAY(orig_cas->when, cas->when, pc);
        LYA_FOR(orig_cas->when, u) {
            ctxp_when(orig_cas->when[u], &cas->when[u], pc);
        }
        break;
    case LYS_RPC:
    case LYS_ACTION:
        orig_act = (const struct lysc_node_action *)orig_node;
        act = (struct lysc_node_action *)node;

        /* when */
        CTXP_SIZED_ARRAY(orig_act->when, act->when, pc);
        LYA_FOR(orig_act->when, u) {
            ctxp_when(orig_act->when[u], &act->when[u], pc);
        }

        /* input */
        ly_ctxp_ref_ht_add(&orig_act->input, &act->input, pc->ref_ht);

        /* the input itself, just to fill the common members */
        ctxp_node(&orig_act->input.node, &act->input.node, pc);

        /* input children */
        ctxp_children(orig_act->input.child, &act->input.child, pc);

        /* input musts */
        CTXP_SIZED_ARRAY(orig_act->input.musts, act->input.musts, pc);
        LYA_FOR(orig_act->input.musts, u) {
            ctxp_must(&orig_act->input.musts[u], &act->input.musts[u], pc);
        }

        /* output */
        ly_ctxp_ref_ht_add(&orig_act->output, &act->output, pc->ref_ht);

        /* the output itself, just to fill the common members */
        ctxp_node(&orig_act->output.node, &act->output.node, pc);

        /* output children */
        ctxp_children(orig_act->output.child, &act->output.child, pc);

        /* output musts */
        CTXP_SIZED_ARRAY(orig_act->output.musts, act->output.musts, pc);
        LYA_FOR(orig_act->output.musts, u) {
            ctxp_must(&orig_act->output.musts[u], &act->output.musts[u], pc);
        }
        break;
    case LYS_NOTIF:
        orig_notif = (const struct lysc_node_notif *)orig_node;
        notif = (struct lysc_node_notif *)node;

        /* children */
        ctxp_children(orig_notif->child, &notif->child, pc);

        /* musts */
        CTXP_SIZED_ARRAY(orig_notif->musts, notif->musts, pc);
        LYA_FOR(orig_notif->musts, u) {
            ctxp_must(&orig_notif->musts[u], &notif->musts[u], pc);
        }

        /* when */
        CTXP_SIZED_ARRAY(orig_notif->when, notif->when, pc);
        LYA_FOR(orig_notif->when, u) {
            ctxp_when(orig_notif->when[u], &notif->when[u], pc);
        }
        break;
    case LYS_INPUT:
    case LYS_OUTPUT:
        /* nothing to do, only the common members were filled */
        break;
    default:
        LOGINT(NULL);
        break;
    }
}

static void
ctxp_compiled(const struct lysc_module *orig_compiled, struct lysc_module *compiled, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;

    if (orig_compiled->exts) {
        /* may be referenced in the parent */
        ly_ctxp_ref_ht_add(orig_compiled, compiled, pc->ref_ht);
    }

    /* mod */
    ly_ctxp_ref_ht_get(orig_compiled->mod, 0, pc, (void **)&compiled->mod);

    /* features, SIZED_ARRAY but needs special code because of tampered count */
    if (orig_compiled->features) {
        u = LYA_COUNT(orig_compiled->features);
        ctxp_write(&u, sizeof u, pc, NULL);
        ly_ctxp_alloc((u + 1) * sizeof *orig_compiled->features, pc, (void **)&compiled->features);
    } else {
        compiled->features = NULL;
    }
    LYA_FOR(orig_compiled->features, u) {
        ly_ctxp_ref_ht_get(orig_compiled->features[u], 0, pc, (void **)&compiled->features[u]);
    }
    if (compiled->features) {
        /* last NULL that is not counted in the array count */
        compiled->features[LYA_COUNT(compiled->features)] = NULL;
    }

    /* data, referenced */
    ctxp_children(orig_compiled->data, &compiled->data, pc);

    /* rpcs, referenced */
    ctxp_children((const struct lysc_node *)orig_compiled->rpcs, (struct lysc_node **)&compiled->rpcs, pc);

    /* notifs, referenced */
    ctxp_children((const struct lysc_node *)orig_compiled->notifs, (struct lysc_node **)&compiled->notifs, pc);

    /* exts */
    CTXP_SIZED_ARRAY(orig_compiled->exts, compiled->exts, pc);
    LYA_FOR(orig_compiled->exts, u) {
        ctxp_ext(&orig_compiled->exts[u], &compiled->exts[u], pc);
    }
}

static void
ctxp_extension(const struct lysc_ext *orig_extension, struct lysc_ext *extension, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;

    ly_ctxp_ref_ht_get(orig_extension->name, 0, pc, (void **)&extension->name);
    ly_ctxp_ref_ht_get(orig_extension->argname, 0, pc, (void **)&extension->argname);

    CTXP_SIZED_ARRAY(orig_extension->exts, extension->exts, pc);
    LYA_FOR(orig_extension->exts, u) {
        ctxp_ext(&orig_extension->exts[u], &extension->exts[u], pc);
    }

    /* static structures in the shared library */
    extension->plugin_ref = orig_extension->plugin_ref;

    ly_ctxp_ref_ht_get(orig_extension->module, 0, pc, (void **)&extension->module);
    extension->flags = orig_extension->flags;
}

static void
ctxp_identity(const struct lysc_ident *orig_ident, struct lysc_ident *ident, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;

    ly_ctxp_ref_ht_get(orig_ident->name, 0, pc, (void **)&ident->name);
    ly_ctxp_ref_ht_get(orig_ident->dsc, 0, pc, (void **)&ident->dsc);
    ly_ctxp_ref_ht_get(orig_ident->ref, 0, pc, (void **)&ident->ref);
    ly_ctxp_ref_ht_get(orig_ident->module, 0, pc, (void **)&ident->module);

    /* reference */
    CTXP_SIZED_ARRAY(orig_ident->derived, ident->derived, pc);
    LYA_FOR(orig_ident->derived, u) {
        ly_ctxp_orig_ref_add(orig_ident->derived[u], pc, (void **)&ident->derived[u]);
    }

    CTXP_SIZED_ARRAY(orig_ident->exts, ident->exts, pc);
    LYA_FOR(orig_ident->exts, u) {
        ctxp_ext(&orig_ident->exts[u], &ident->exts[u], pc);
    }

    ident->flags = orig_ident->flags;
}

static void
ctxp_submodule(const struct lysc_submodule *orig_submod, struct lysc_submodule *submod, struct ly_ctxp_ctx *pc)
{
    ly_ctxp_ref_ht_get(orig_submod->name, 0, pc, (void **)&submod->name);
    ly_ctxp_ref_ht_get(orig_submod->revision, 0, pc, (void **)&submod->revision);
    ly_ctxp_ref_ht_get(orig_submod->filepath, 0, pc, (void **)&submod->filepath);
}

static void
ctxp_module(const struct lys_module *orig_mod, struct lys_module *mod, struct ly_ctxp_ctx *pc)
{
    LYA_COUNT_T u;

    /* ctx already set */

    /* strings */
    ly_ctxp_ref_ht_get(orig_mod->name, 0, pc, (void **)&mod->name);
    ly_ctxp_ref_ht_get(orig_mod->revision, 0, pc, (void **)&mod->revision);
    ly_ctxp_ref_ht_get(orig_mod->ns, 0, pc, (void **)&mod->ns);
    ly_ctxp_ref_ht_get(orig_mod->prefix, 0, pc, (void **)&mod->prefix);
    ly_ctxp_ref_ht_get(orig_mod->filepath, 0, pc, (void **)&mod->filepath);
    ly_ctxp_ref_ht_get(orig_mod->org, 0, pc, (void **)&mod->org);
    ly_ctxp_ref_ht_get(orig_mod->contact, 0, pc, (void **)&mod->contact);
    ly_ctxp_ref_ht_get(orig_mod->dsc, 0, pc, (void **)&mod->dsc);
    ly_ctxp_ref_ht_get(orig_mod->ref, 0, pc, (void **)&mod->ref);

    /* no parsed modules */
    mod->parsed = NULL;

    /* compiled */
    CTXP_OPTIONAL_STRUCT(ctxp_compiled, orig_mod->compiled, mod->compiled, pc);

    /* extensions, referenced */
    CTXP_SIZED_ARRAY(orig_mod->extensions, mod->extensions, pc);
    LYA_FOR(orig_mod->extensions, u) {
        ly_ctxp_ref_ht_add(&orig_mod->extensions[u], &mod->extensions[u], pc->ref_ht);
        ctxp_extension(&orig_mod->extensions[u], &mod->extensions[u], pc);
    }

    /* identities, referenced */
    CTXP_SIZED_ARRAY(orig_mod->identities, mod->identities, pc);
    LYA_FOR(orig_mod->identities, u) {
        ly_ctxp_ref_ht_add(&orig_mod->identities[u], &mod->identities[u], pc->ref_ht);
        ctxp_identity(&orig_mod->identities[u], &mod->identities[u], pc);
    }

    /* submodules */
    CTXP_SIZED_ARRAY(orig_mod->submodules, mod->submodules, pc);
    LYA_FOR(orig_mod->submodules, u) {
        ctxp_submodule(&orig_mod->submodules[u], &mod->submodules[u], pc);
    }

    /* augmented_by, reference */
    CTXP_SIZED_ARRAY(orig_mod->augmented_by, mod->augmented_by, pc);
    LYA_FOR(orig_mod->augmented_by, u) {
        ly_ctxp_orig_ref_add(orig_mod->augmented_by[u], pc, (void **)&mod->augmented_by[u]);
    }

    /* deviated_by, reference */
    CTXP_SIZED_ARRAY(orig_mod->deviated_by, mod->deviated_by, pc);
    LYA_FOR(orig_mod->deviated_by, u) {
        ly_ctxp_orig_ref_add(orig_mod->deviated_by[u], pc, (void **)&mod->deviated_by[u]);
    }

    /* flags */
    mod->implemented = orig_mod->implemented;
    mod->to_compile = orig_mod->to_compile;
    mod->version = orig_mod->version;
    mod->latest_revision = orig_mod->latest_revision;
}

void
ly_ctxp_context_print(const struct ly_ctx *orig_ctx, struct ly_ctxp_ctx *pc)
{
    uint32_t i;
    struct ly_ctx *ctx;

    /* alloc ctx and store it in HT for references */
    ctx = ly_ctxp_alloc(sizeof *ctx, pc, NULL);
    ly_ctxp_ref_ht_add(orig_ctx, ctx, pc->ref_ht);

    /* set options so they can be read by other functions */
    ctx->opts = orig_ctx->opts | LY_CTX_INT_IMMUTABLE;

    /* strings from the dictionary */
    ctxp_dict_strings(orig_ctx->dict.hash_tab, pc);

    /* dictionary, unused */
    memset(&ctx->dict, 0, sizeof ctx->dict);

    /* no search paths */
    memset(&ctx->search_paths, 0, sizeof ctx->search_paths);

    /* modules, referenced, 2 loops because of augments (forward reference) */
    ctxp_set(&orig_ctx->modules, &ctx->modules, pc);
    for (i = 0; i < ctx->modules.count; ++i) {
        /* allocate the shared module and store its new address in HT so it can be referenced;
         * set only the context for extension callbacks (schema-mount) */
        ly_ctxp_alloc(sizeof(struct lys_module), pc, (void **)&ctx->modules.objs[i]);
        ly_ctxp_ptr_ref_add(ctx, pc, (void **)&((struct lys_module *)ctx->modules.objs[i])->ctx);
        ly_ctxp_ref_ht_add(orig_ctx->modules.objs[i], ctx->modules.objs[i], pc->ref_ht);
    }
    for (i = 0; i < ctx->modules.count; ++i) {
        /* parse the modules */
        ctxp_module(orig_ctx->modules.objs[i], ctx->modules.objs[i], pc);
    }

    /* no imp cb */
    ctx->imp_clb = NULL;
    ctx->imp_clb_data = NULL;

    /* no unres */
    memset(&ctx->unres, 0, sizeof ctx->unres);

    /* change_count, options already set */
    ctx->change_count = orig_ctx->change_count;

    /* ctx hash */
    ctx->mod_hash = orig_ctx->mod_hash;

    /* no dynamic plugin support */
    memset(&ctx->plugins_types, 0, sizeof ctx->plugins_types);
    memset(&ctx->plugins_extensions, 0, sizeof ctx->plugins_extensions);

    /* parent context, needs to be set manually */
    ctx->parent_ctx = NULL;
}

LY_ERR
ly_ctxp_ext_stmts_storage_print(const struct lysc_ext_substmt *orig_substmts, struct lysc_ext_substmt *substmts,
        struct ly_ctxp_ctx *pc)
{
    LY_ERR rc = LY_SUCCESS;
    LYA_COUNT_T u, v;
    const struct lysc_node *node;

    LYA_FOR(orig_substmts, u) {
        assert(orig_substmts[u].stmt == substmts[u].stmt);

        if (!orig_substmts[u].storage_p) {
            /* nothing is compiled */
            continue;
        }

        switch (orig_substmts[u].stmt) {
        case LY_STMT_NOTIFICATION:
        case LY_STMT_INPUT:
        case LY_STMT_OUTPUT:
        case LY_STMT_ACTION:
        case LY_STMT_RPC:
        case LY_STMT_ANYDATA:
        case LY_STMT_ANYXML:
        case LY_STMT_CASE:
        case LY_STMT_CHOICE:
        case LY_STMT_CONTAINER:
        case LY_STMT_LEAF:
        case LY_STMT_LEAF_LIST:
        case LY_STMT_LIST:
        case LY_STMT_USES:
            node = *(const struct lysc_node **)orig_substmts[u].storage_p;

            /* ht check, make sure the node list is stored only once */
            ly_ctxp_ref_ht_get(node, 1, pc, substmts[u].storage_p);
            if (*substmts[u].storage_p) {
                break;
            }

            ctxp_children(node, (struct lysc_node **)substmts[u].storage_p, pc);
            break;
        case LY_STMT_ARGUMENT:
        case LY_STMT_CONTACT:
        case LY_STMT_DESCRIPTION:
        case LY_STMT_ERROR_APP_TAG:
        case LY_STMT_ERROR_MESSAGE:
        case LY_STMT_KEY:
        case LY_STMT_MODIFIER:
        case LY_STMT_NAMESPACE:
        case LY_STMT_ORGANIZATION:
        case LY_STMT_PRESENCE:
        case LY_STMT_REFERENCE:
        case LY_STMT_UNITS:
            /* string, in the dictionary */
            ly_ctxp_ref_ht_get(*orig_substmts[u].storage_p, 0, pc, substmts[u].storage_p);
            break;
        case LY_STMT_BIT:
        case LY_STMT_ENUM: {
            const struct lysc_type_bitenum_item *orig_enums = *orig_substmts[u].storage_p;
            struct lysc_type_bitenum_item *enums = *substmts[u].storage_p;

            CTXP_SIZED_ARRAY(orig_enums, enums, pc);
            LYA_FOR(orig_enums, v) {
                ctxp_enum(&orig_enums[v], &enums[v], pc);
            }
            break;
        }
        case LY_STMT_CONFIG:
        case LY_STMT_MANDATORY:
        case LY_STMT_ORDERED_BY:
        case LY_STMT_STATUS:
            memcpy((uint16_t *)substmts[u].storage_p, (uint16_t *)orig_substmts[u].storage_p, sizeof(uint16_t));
            break;
        case LY_STMT_EXTENSION_INSTANCE: {
            const struct lysc_ext_instance *orig_exts = *orig_substmts[u].storage_p;
            struct lysc_ext_instance *exts = *substmts[u].storage_p;

            CTXP_SIZED_ARRAY(orig_exts, exts, pc);
            LYA_FOR(orig_exts, v) {
                ctxp_ext(&orig_exts[v], &exts[v], pc);
            }
            break;
        }
        case LY_STMT_FRACTION_DIGITS:
        case LY_STMT_REQUIRE_INSTANCE:
            memcpy((uint8_t *)substmts[u].storage_p, (uint8_t *)orig_substmts[u].storage_p, sizeof(uint8_t));
            break;
        case LY_STMT_IDENTITY: {
            const struct lysc_ident *orig_identities = *orig_substmts[u].storage_p;
            struct lysc_ident *identities = *substmts[u].storage_p;

            CTXP_SIZED_ARRAY(orig_identities, identities, pc);
            LYA_FOR(orig_identities, v) {
                ctxp_identity(&orig_identities[v], &identities[v], pc);
            }
            break;
        }
        case LY_STMT_LENGTH:
        case LY_STMT_RANGE:
            ly_ctxp_alloc(sizeof(struct lysc_range), pc, substmts[u].storage_p);
            ctxp_range(*orig_substmts[u].storage_p, *substmts[u].storage_p, pc);
            break;
        case LY_STMT_MAX_ELEMENTS:
        case LY_STMT_MIN_ELEMENTS:
            memcpy((uint32_t *)substmts[u].storage_p, (uint32_t *)orig_substmts[u].storage_p, sizeof(uint32_t));
            break;
        case LY_STMT_MUST: {
            const struct lysc_must *orig_musts = *orig_substmts[u].storage_p;
            struct lysc_must *musts = *substmts[u].storage_p;

            CTXP_SIZED_ARRAY(orig_musts, musts, pc);
            LYA_FOR(orig_musts, v) {
                ctxp_must(&orig_musts[v], &musts[v], pc);
            }
            break;
        }
        case LY_STMT_PATTERN: {
            const struct lysc_pattern **orig_patterns = *orig_substmts[u].storage_p;
            struct lysc_pattern **patterns = *substmts[u].storage_p;

            CTXP_SIZED_ARRAY(orig_patterns, patterns, pc);
            LYA_FOR(orig_patterns, v) {
                ctxp_pattern(orig_patterns[v], &patterns[v], pc);
            }
            break;
        }
        case LY_STMT_POSITION:
        case LY_STMT_VALUE:
            memcpy(substmts[u].storage_p, orig_substmts[u].storage_p, sizeof(uint64_t));
            break;
        case LY_STMT_TYPE:
            ctxp_type(*orig_substmts[u].storage_p, (struct lysc_type **)substmts[u].storage_p, pc);
            break;
        case LY_STMT_WHEN:
            ctxp_when(*orig_substmts[u].storage_p, (struct lysc_when **)substmts[u].storage_p, pc);
            break;
        case LY_STMT_IF_FEATURE:
            /* not compiled, but can be a substatement */
            break;
        case LY_STMT_NONE:
        case LY_STMT_AUGMENT:
        case LY_STMT_GROUPING:
        case LY_STMT_BASE:
        case LY_STMT_BELONGS_TO:
        case LY_STMT_DEFAULT:
        case LY_STMT_DEVIATE:
        case LY_STMT_DEVIATION:
        case LY_STMT_EXTENSION:
        case LY_STMT_FEATURE:
        case LY_STMT_IMPORT:
        case LY_STMT_INCLUDE:
        case LY_STMT_MODULE:
        case LY_STMT_PATH:
        case LY_STMT_PREFIX:
        case LY_STMT_REFINE:
        case LY_STMT_REVISION:
        case LY_STMT_REVISION_DATE:
        case LY_STMT_SUBMODULE:
        case LY_STMT_TYPEDEF:
        case LY_STMT_UNIQUE:
        case LY_STMT_YANG_VERSION:
        case LY_STMT_YIN_ELEMENT:
        case LY_STMT_SYNTAX_SEMICOLON:
        case LY_STMT_SYNTAX_LEFT_BRACE:
        case LY_STMT_SYNTAX_RIGHT_BRACE:
        case LY_STMT_ARG_TEXT:
        case LY_STMT_ARG_VALUE:
            /* not compiled, unreachable */
            LOGINT(NULL);
            rc = LY_EINT;
            goto cleanup;
        }
    }

cleanup:
    return rc;
}
