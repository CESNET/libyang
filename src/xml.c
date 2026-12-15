/**
 * @file xml.c
 * @author Radek Krejci <rkrejci@cesnet.cz>
 * @author Michal Vasko <mvasko@cesnet.cz>
 * @brief Generic XML parser implementation for libyang
 *
 * Copyright (c) 2015 - 2026 CESNET, z.s.p.o.
 *
 * This source code is licensed under BSD 3-Clause License (the "License").
 * You may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     https://opensource.org/licenses/BSD-3-Clause
 */

#define _GNU_SOURCE

#include "xml.h"

#include <assert.h>
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "compat.h"
#include "in_internal.h"
#include "ly_common.h"
#include "out_internal.h"
#include "tree_schema_internal.h"

static LY_ERR lyxml_next_attr_content(struct lyxml_ctx *xmlctx, const char **value, uint32_t *value_len, ly_bool *ws_only,
        ly_bool *dynamic);

/**
 * @brief Check whether we can read current character.
 *
 * @param[in] xmlctx XML parser.
 * @param[in] count Count of characters to check.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_check_read(struct lyxml_ctx *xmlctx, uint32_t count)
{
    LY_CHECK_ERR_RET(ly_in_check_read(xmlctx->in, count), LOGVAL(xmlctx->ctx, NULL, LY_VCODE_EOF), LY_EVALID);

    return LY_SUCCESS;
}

/**
 * @brief Skip all WS characters.
 *
 * Next character is checked for EOF.
 *
 * @param[in] xmlctx XML parser.
 * @param[out] is_eof Set to 1 on EOF. If not set, EOF is an error.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_skip_ws(struct lyxml_ctx *xmlctx, ly_bool *is_eof)
{
    if (is_eof) {
        *is_eof = 0;
    }

    while (1) {
        if (ly_in_check_read(xmlctx->in, 1)) {
            if (is_eof) {
                *is_eof = 1;
                return LY_SUCCESS;
            } else {
                goto error_eof;
            }
        }

        switch (xmlctx->in->current[0]) {
        case '\n':
            LY_IN_NEW_LINE(xmlctx->in);
        /* fallthrough */
        case ' ':
        case '\t':
        case '\r':
            break;
        default:
            /* non-WS */
            return LY_SUCCESS;
        }

        /* skip the WS */
        ++xmlctx->in->current;
    }

    return LY_SUCCESS;

error_eof:
    LOGVAL(xmlctx->ctx, NULL, LY_VCODE_EOF);
    return LY_EVALID;
}

/**
 * @brief Get a UTF8 character.
 *
 * Does NOT move the input.
 *
 * @param[in] xmlctx XML parser.
 * @param[out] utf8_char Parsed UTF8 character.
 * @param[out] bytes_read Size of @p utf8_char.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_get_utf8(struct lyxml_ctx *xmlctx, uint32_t *utf8_char, uint32_t *bytes_read)
{
    const char *input;

    if (!ly_in_check_read(xmlctx->in, 4)) {
        /* can use input */
        input = xmlctx->in->current;
    } else if (!ly_in_check_read(xmlctx->in, 3)) {
        /* only 3 chars left */
        memcpy(utf8_char, xmlctx->in->current, 3);
        input = (void *)utf8_char;
    } else if (!ly_in_check_read(xmlctx->in, 2)) {
        /* only 2 chars left */
        memcpy(utf8_char, xmlctx->in->current, 2);
        input = (void *)utf8_char;
    } else if (!ly_in_check_read(xmlctx->in, 1)) {
        /* only 1 char left */
        memcpy(utf8_char, xmlctx->in->current, 1);
        input = (void *)utf8_char;
    } else {
        /* EOF */
        LOGVAL(xmlctx->ctx, NULL, LY_VCODE_EOF);
        return LY_EVALID;
    }

    LY_CHECK_ERR_RET(ly_getutf8(&input, utf8_char, bytes_read),
            LOGVAL(xmlctx->ctx, NULL, LY_VCODE_INCHAR, input[0]),
            LY_EVALID);

    return LY_SUCCESS;
}

/**
 * @brief Log LY_VCODE_INSTREXP validation error.
 *
 * @param[in] xmlctx XML parser.
 * @param[in] param Validation code const parameter.
 */
static void
lyxml_logval_instrexp(struct lyxml_ctx *xmlctx, const char *param)
{
    size_t n;

    n = (xmlctx->in->bounded ? (xmlctx->in->length - (xmlctx->in->current - xmlctx->in->start)) : 0);

    LOGVAL(xmlctx->ctx, NULL, LY_VCODE_INSTREXP, LY_VCODE_INSTREXP_len(xmlctx->in->current, n), xmlctx->in->current,
            param);
}

/**
 * @brief Get the length of the input data to print in an error message.
 *
 * @param[in] xmlctx XML parser.
 * @param[in] offset Offset of the printed data before the current input position.
 * @param[in] max Maximum length to print.
 * @return Length to use with the "%.*s" format.
 */
static int
lyxml_logval_len(const struct lyxml_ctx *xmlctx, uint32_t offset, uint32_t max)
{
    size_t len = max;

    if (xmlctx->in->bounded) {
        len = xmlctx->in->length - (xmlctx->in->current - xmlctx->in->start) + offset;
        if (len > max) {
            len = max;
        }
    }

    return (int)len;
}

/**
 * @brief Ignore and skip any characters until the delim of the size delim_len is read, including the delim
 *
 * @param[in] xmlctx XML parser context to provide input handler and libyang context
 * @param[in] in input handler to read the data, it is updated only in case the section is correctly terminated.
 * @param[in] delim Delimiter to detect end of the section.
 * @param[in] delim_len Length of the delimiter string to use.
 * @param[in] sectname Section name to refer in error message.
 */
static LY_ERR
skip_section(struct lyxml_ctx *xmlctx, const char *delim, uint32_t delim_len, const char *sectname)
{
    uint32_t i;
    register const char *input, *a, *b;
    uint64_t parsed = 0, newlines = 0;

    for (input = xmlctx->in->current; ; ++input, ++parsed) {
        LY_CHECK_RET(lyxml_check_read(xmlctx, parsed + 1));
        if (!*input) {
            break;
        }

        if (*input != *delim) {
            if (*input == '\n') {
                ++newlines;
            }
            continue;
        }
        a = input;
        b = delim;
        for (i = 0; i < delim_len; ++i) {
            LY_CHECK_RET(lyxml_check_read(xmlctx, parsed + i + 1));

            if (*a++ != *b++) {
                break;
            }
        }
        if (i == delim_len) {
            /* delim found */
            xmlctx->in->line += newlines;
            xmlctx->in->current += parsed + delim_len;
            return LY_SUCCESS;
        }
    }

    /* delim not found,
     * do not update input handler to refer to the beginning of the section in error message */
    LOGVAL(xmlctx->ctx, NULL, LY_VCODE_NTERM, sectname);
    return LY_EVALID;
}

/**
 * @brief Check/Get an XML identifier from the input string.
 *
 * The identifier must have at least one valid character complying the name start character constraints.
 * The identifier is terminated by the first character, which does not comply to the name character constraints.
 *
 * See https://www.w3.org/TR/xml-names/#NT-NCName
 *
 * @param[in] xmlctx XML context.
 * @param[out] start Pointer to the start of the identifier.
 * @param[out] end Pointer ot the end of the identifier.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_parse_identifier(struct lyxml_ctx *xmlctx, const char **start, const char **end)
{
    const char *s;
    uint32_t c, parsed;

    s = xmlctx->in->current;

    /* check NameStartChar (minus colon) */
    LY_CHECK_RET(lyxml_get_utf8(xmlctx, &c, &parsed));
    if (!is_xmlqnamestartchar(c)) {
        LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "Identifier \"%.*s\" starts with an invalid character.",
                lyxml_logval_len(xmlctx, 0, LY_VCODE_INSTREXP_MAXLEN), xmlctx->in->current);
        return LY_EVALID;
    }

    /* check rest of the identifier */
    do {
        /* move only successfully parsed bytes */
        xmlctx->in->current += parsed;

        /* next char */
        LY_CHECK_RET(lyxml_get_utf8(xmlctx, &c, &parsed));
    } while (is_xmlqnamechar(c));

    *start = s;
    *end = xmlctx->in->current;
    return LY_SUCCESS;
}

/**
 * @brief Add namespace definition into XML context.
 *
 * Namespaces from a single element are supposed to be added sequentially together (not interleaved by a namespace from other
 * element). This mimic namespace visibility, since the namespace defined in element E is not visible from its parents or
 * siblings. On the other hand, namespace from a parent element can be redefined in a child element. This is also reflected
 * by lyxml_ns_get() which returns the most recent namespace definition for the given prefix.
 *
 * When leaving processing of a subtree of some element (after it is removed from xmlctx->elements), caller is supposed to call
 * lyxml_ns_rm() to remove all the namespaces defined in such an element from the context.
 *
 * @param[in] xmlctx XML context to work with.
 * @param[in] prefix Pointer to the namespace prefix. Can be NULL for default namespace.
 * @param[in] prefix_len Length of the prefix.
 * @param[in] uri Namespace URI (value) to store directly. Value is always spent.
 * @return LY_ERR values.
 */
static LY_ERR
lyxml_ns_add(struct lyxml_ctx *xmlctx, const char *prefix, uint32_t prefix_len, char *uri)
{
    LY_ERR rc = LY_SUCCESS;
    struct lyxml_ns *ns;
    uint32_t i;

    /* check for duplicates */
    if (xmlctx->ns.count) {
        i = xmlctx->ns.count;
        do {
            --i;
            ns = xmlctx->ns.objs[i];
            if (ns->depth < xmlctx->elements.count) {
                /* only namespaces of parents, no need to check further */
                break;
            } else if (prefix && ns->prefix && !ly_strncmp(ns->prefix, prefix, prefix_len)) {
                if (!strcmp(ns->uri, uri)) {
                    /* exact same prefix and namespace, ignore */
                    goto cleanup;
                }

                LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "Duplicate XML NS prefix \"%s\" used for namespaces \"%s\" and \"%s\".",
                        ns->prefix, ns->uri, uri);
                rc = LY_EVALID;
                goto cleanup;
            } else if (!prefix && !ns->prefix) {
                if (!strcmp(ns->uri, uri)) {
                    /* exact same default namespace, ignore */
                    goto cleanup;
                }

                LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "Duplicate default XML namespaces \"%s\" and \"%s\".", ns->uri, uri);
                rc = LY_EVALID;
                goto cleanup;
            }
        } while (i);
    }

    ns = malloc(sizeof *ns);
    LY_CHECK_ERR_GOTO(!ns, LOGMEM(xmlctx->ctx); rc = LY_EMEM, cleanup);

    /* we need to connect the depth of the element where the namespace is defined with the
     * namespace record to be able to maintain (remove) the record when the parser leaves
     * (to its sibling or back to the parent) the element where the namespace was defined */
    ns->depth = xmlctx->elements.count;

    ns->uri = uri;
    if (prefix) {
        ns->prefix = strndup(prefix, prefix_len);
        LY_CHECK_ERR_GOTO(!ns->prefix, LOGMEM(xmlctx->ctx); free(ns); rc = LY_EMEM, cleanup);
    } else {
        ns->prefix = NULL;
    }

    rc = ly_set_add(&xmlctx->ns, ns, 1, NULL);
    LY_CHECK_ERR_GOTO(rc, free(ns->prefix); free(ns), cleanup);

    /* successfully stored */
    uri = NULL;

cleanup:
    free(uri);
    return rc;
}

void
lyxml_ns_rm(struct lyxml_ctx *xmlctx)
{
    struct lyxml_ns *ns;
    uint32_t u;

    if (!xmlctx->ns.count) {
        return;
    }

    u = xmlctx->ns.count;
    do {
        --u;
        ns = (struct lyxml_ns *)xmlctx->ns.objs[u];

        if (ns->depth != xmlctx->elements.count + 1) {
            /* we are done, the namespaces from a single element are supposed to be together */
            break;
        }

        /* remove the ns structure */
        free(ns->prefix);
        free(ns->uri);
        free(ns);
        --xmlctx->ns.count;
    } while (u);

    if (!xmlctx->ns.count) {
        /* cleanup the xmlctx's namespaces storage */
        ly_set_erase(&xmlctx->ns, NULL);
    }
}

const struct lyxml_ns *
lyxml_ns_get(const struct ly_set *ns_set, const char *prefix, uint32_t prefix_len)
{
    struct lyxml_ns *ns;
    uint32_t u;

    if (!ns_set->count) {
        return NULL;
    }

    u = ns_set->count;
    do {
        --u;
        ns = (struct lyxml_ns *)ns_set->objs[u];

        if (prefix && prefix_len) {
            if (ns->prefix && !ly_strncmp(ns->prefix, prefix, prefix_len)) {
                return ns;
            }
        } else if (!ns->prefix) {
            /* default namespace */
            return ns;
        }
    } while (u);

    return NULL;
}

/**
 * @brief Skip in the input until EOF or just after the opening tag.
 * Handles special XML constructs (comment, cdata, doctype).
 *
 * @param[in] xmlctx XML context to use.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_skip_until_end_or_after_otag(struct lyxml_ctx *xmlctx)
{
    const struct ly_ctx *ctx = xmlctx->ctx; /* shortcut */
    const char *endtag, *sectname;
    uint32_t endtag_len;
    ly_bool is_eof;

    while (1) {
        lyxml_skip_ws(xmlctx, &is_eof);

        if (is_eof || (xmlctx->in->current[0] == '\0')) {
            /* EOF */
            if (xmlctx->elements.count) {
                LOGVAL(ctx, NULL, LY_VCODE_EOF);
                return LY_EVALID;
            }
            return LY_SUCCESS;
        } else if (xmlctx->in->current[0] != '<') {
            lyxml_logval_instrexp(xmlctx, "element tag start ('<')");
            return LY_EVALID;
        }
        ++xmlctx->in->current;

        LY_CHECK_RET(lyxml_check_read(xmlctx, 1));
        if (xmlctx->in->current[0] == '\0') {
            /* EOF right after '<' */
            LOGVAL(ctx, NULL, LY_VCODE_EOF);
            return LY_EVALID;
        } else if (xmlctx->in->current[0] == '!') {
            ++xmlctx->in->current;

            /* sections to ignore */
            LY_CHECK_RET(lyxml_check_read(xmlctx, ly_strlen_const("DOCTYPE")));
            if (!strncmp(xmlctx->in->current, "--", 2)) {
                /* comment */
                xmlctx->in->current += 2;
                sectname = "Comment";
                endtag = "-->";
                endtag_len = ly_strlen_const("-->");
            } else if (!strncmp(xmlctx->in->current, "DOCTYPE", ly_strlen_const("DOCTYPE"))) {
                /* Document type declaration - not supported */
                LOGVAL(ctx, NULL, LY_VCODE_NSUPP, "Document Type Declaration");
                return LY_EVALID;
            } else {
                LOGVAL(ctx, NULL, LYVE_SYNTAX, "Unknown XML section \"%.*s\".",
                        lyxml_logval_len(xmlctx, 2, LY_VCODE_INSTREXP_MAXLEN), &xmlctx->in->current[-2]);
                return LY_EVALID;
            }
            LY_CHECK_RET(skip_section(xmlctx, endtag, endtag_len, sectname));
        } else if (xmlctx->in->current[0] == '?') {
            LY_CHECK_RET(skip_section(xmlctx, "?>", 2, "Declaration"));
        } else {
            /* other non-WS character */
            break;
        }
    }

    return LY_SUCCESS;
}

/**
 * @brief Parse QName.
 *
 * @param[in] xmlctx XML context to use.
 * @param[out] prefix Parsed prefix, may be NULL.
 * @param[out] prefix_len Length of @p prefix.
 * @param[out] name Parsed name.
 * @param[out] name_len Length of @p name.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_parse_qname(struct lyxml_ctx *xmlctx, const char **prefix, uint32_t *prefix_len, const char **name, uint32_t *name_len)
{
    const char *start, *end;

    *prefix = NULL;
    *prefix_len = 0;

    LY_CHECK_RET(lyxml_parse_identifier(xmlctx, &start, &end));
    LY_CHECK_RET(lyxml_check_read(xmlctx, 1));
    if (end[0] == ':') {
        /* we have prefixed identifier */
        if (((uint64_t)(end - start)) > UINT32_MAX) {
            LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "XML qualified name prefix too long.");
            return LY_EINVAL;
        }

        *prefix = start;
        *prefix_len = end - start;

        ++xmlctx->in->current;
        LY_CHECK_RET(lyxml_parse_identifier(xmlctx, &start, &end));
    }

    if (((uint64_t)(end - start)) > UINT32_MAX) {
        LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "XML qualified name too long.");
        return LY_EINVAL;
    }

    *name = start;
    *name_len = end - start;
    return LY_SUCCESS;
}

/**
 * @brief Prepare buffer for new data.
 *
 * @param[in] xmlctx XML context to use.
 * @param[in] start Input start.
 * @param[in] need_space Needed additional free space that is allocated.
 * @param[in,out] buf Dynamic buffer.
 * @param[in,out] len Current @p buf length (used characters).
 * @param[in,out] size Current @p buf size (allocated characters).
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_parse_value_use_buf(struct lyxml_ctx *xmlctx, const char *start, uint32_t need_space, char **buf, uint32_t *len,
        uint32_t *size)
{
    uint64_t req_size, parsed_size;

    /* initial buffer content */
    parsed_size = (*buf ? 0 : xmlctx->in->current - start);

    /* overflow check */
    req_size = (uint64_t)*len + parsed_size + (uint64_t)need_space;
    if (req_size > UINT32_MAX) {
        LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "XML value too long.");
        return LY_EINVAL;
    }

    /* allocate needed space */
    if (req_size > *size) {
        /* extra space for ending '\0' to avoid realloc */
        *buf = ly_realloc(*buf, req_size + 1);
        LY_CHECK_ERR_RET(!*buf, LOGMEM(xmlctx->ctx), LY_EMEM);
        *size = req_size + 1;
    }

    if (!*len && parsed_size) {
        /* copy initial buffer */
        memcpy(*buf, start, parsed_size);
        *len += parsed_size;
    }

    return LY_SUCCESS;
}

/**
 * @brief Parse character or entity reference in an XML value.
 *
 * @param[in] xmlctx XML parser.
 * @param[in] buf Buffer with size large enough for the reference.
 * @param[in,out] len Length of @p buf, is updated.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_parse_value_reference(struct lyxml_ctx *xmlctx, char *buf, uint32_t *len)
{
    const struct ly_ctx *ctx = xmlctx->ctx;
    const char *p;
    uint32_t n, u;

    assert(xmlctx->in->current[0] == '&');

    /* next char */
    ++xmlctx->in->current;
    LY_CHECK_GOTO(lyxml_check_read(xmlctx, 1), error);

    if (xmlctx->in->current[0] == '#') {
        p = &xmlctx->in->current[-1];
        ++xmlctx->in->current;

        /* character reference */
        LY_CHECK_GOTO(lyxml_check_read(xmlctx, 2), error);
        if (isdigit(xmlctx->in->current[0])) {
            n = 0;
            do {
                if (n > 0x10ffff) {
                    /* too large, would overflow */
                    LOGVAL(ctx, NULL, LYVE_SYNTAX, "Invalid character reference \"%.12s\".", p);
                    goto error;
                }
                n = (LY_BASE_DEC * n) + (xmlctx->in->current[0] - '0');

                ++xmlctx->in->current;
                LY_CHECK_GOTO(lyxml_check_read(xmlctx, 1), error);
            } while (isdigit(xmlctx->in->current[0]));
        } else if ((xmlctx->in->current[0] == 'x') && isxdigit(xmlctx->in->current[1])) {
            ++xmlctx->in->current;

            n = 0;
            do {
                if (n > 0x10ffff) {
                    /* too large, would overflow */
                    LOGVAL(ctx, NULL, LYVE_SYNTAX, "Invalid character reference \"%.12s\".", p);
                    goto error;
                }
                if (isdigit(xmlctx->in->current[0])) {
                    u = (xmlctx->in->current[0] - '0');
                } else if (xmlctx->in->current[0] > 'F') {
                    u = LY_BASE_DEC + (xmlctx->in->current[0] - 'a');
                } else {
                    u = LY_BASE_DEC + (xmlctx->in->current[0] - 'A');
                }
                n = (LY_BASE_HEX * n) + u;

                ++xmlctx->in->current;
                LY_CHECK_GOTO(lyxml_check_read(xmlctx, 1), error);
            } while (isxdigit(xmlctx->in->current[0]));
        } else {
            LOGVAL(ctx, NULL, LYVE_SYNTAX, "Invalid character reference \"%.12s\".", p);
            goto error;
        }

        /* parse ';' */
        if (xmlctx->in->current[0] != ';') {
            lyxml_logval_instrexp(xmlctx, ";");
            goto error;
        }
        ++xmlctx->in->current;

        if (ly_pututf8(&buf[*len], n, &u)) {
            LOGVAL(ctx, NULL, LYVE_SYNTAX, "Invalid character reference \"%.12s\" (0x%08" PRIx32 ").", p, n);
            goto error;
        }
        *len += u;
    } else {
        /* entity reference - only predefined references are supported */
        LY_CHECK_GOTO(lyxml_check_read(xmlctx, 5), error);
        if (!strncmp(&xmlctx->in->current[0], "lt;", ly_strlen_const("lt;"))) {
            buf[(*len)++] = '<';
            xmlctx->in->current += ly_strlen_const("lt;");
        } else if (!strncmp(&xmlctx->in->current[0], "gt;", ly_strlen_const("gt;"))) {
            buf[(*len)++] = '>';
            xmlctx->in->current += ly_strlen_const("gt;");
        } else if (!strncmp(&xmlctx->in->current[0], "amp;", ly_strlen_const("amp;"))) {
            buf[(*len)++] = '&';
            xmlctx->in->current += ly_strlen_const("amp;");
        } else if (!strncmp(&xmlctx->in->current[0], "apos;", ly_strlen_const("apos;"))) {
            buf[(*len)++] = '\'';
            xmlctx->in->current += ly_strlen_const("apos;");
        } else if (!strncmp(&xmlctx->in->current[0], "quot;", ly_strlen_const("quot;"))) {
            buf[(*len)++] = '\"';
            xmlctx->in->current += ly_strlen_const("quot;");
        } else {
            LOGVAL(ctx, NULL, LYVE_SYNTAX,
                    "Entity reference \"%.*s\" not supported, only predefined references allowed.",
                    lyxml_logval_len(xmlctx, 1, 10), &xmlctx->in->current[-1]);
            goto error;
        }
    }

    return LY_SUCCESS;

error:
    return LY_EVALID;
}

/**
 * @brief Parse XML text content (value).
 *
 * @param[in] xmlctx XML context to use.
 * @param[in] endchar Expected character to mark value end.
 * @param[out] value Parsed value.
 * @param[out] length Length of @p value.
 * @param[out] ws_only Whether the value is empty/white-spaces only.
 * @param[out] dynamic Whether the value was dynamically allocated.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_parse_value(struct lyxml_ctx *xmlctx, char endchar, char **value, uint32_t *length, ly_bool *ws_only, ly_bool *dynamic)
{
    const struct ly_ctx *ctx = xmlctx->ctx;
    const char *start, *p;
    char *buf = NULL;
    uint32_t len = 0, size = 0, n, u, c, parsed;
    ly_bool ws = 1;

    assert(xmlctx);

    start = xmlctx->in->current;

    /* parse */
    LY_CHECK_GOTO(lyxml_check_read(xmlctx, 1), error);
    while (xmlctx->in->current[0] != '\0') {
        if (xmlctx->in->current[0] == '&') {
            /* non WS */
            ws = 0;

            /* use buffer and allocate enough for the next character,
             * we will need 4 bytes at most since we support only the predefined
             * (one-char) entities and character references */
            LY_CHECK_GOTO(lyxml_parse_value_use_buf(xmlctx, start, 4, &buf, &len, &size), error);
            LY_CHECK_GOTO(lyxml_parse_value_reference(xmlctx, buf, &len), error);
        } else if (!ly_in_check_read(xmlctx->in, 9) && !strncmp(xmlctx->in->current, "<![CDATA[", 9)) {
            /* skip CDATA tag */
            xmlctx->in->current += ly_strlen_const("<![CDATA[");

            /* CDATA, find the end */
            if (xmlctx->in->bounded) {
                n = (xmlctx->in->length - (xmlctx->in->current - xmlctx->in->start));
                p = strnstr(xmlctx->in->current, "]]>", n);
            } else {
                p = strstr(xmlctx->in->current, "]]>");
            }
            if (!p) {
                LOGVAL(xmlctx->ctx, NULL, LY_VCODE_NTERM, "CDATA");
                goto error;
            }
            u = p - xmlctx->in->current;

            /* use buffer, allocate enough for the whole CDATA */
            start += ly_strlen_const("<![CDATA[");
            LY_CHECK_GOTO(lyxml_parse_value_use_buf(xmlctx, start, u, &buf, &len, &size), error);

            /* check the CDATA characters and analyze them for non WS and newline chars */
            for (n = 0; n < u; n += parsed) {
                LY_CHECK_GOTO(lyxml_get_utf8(xmlctx, &c, &parsed), error);
                switch (xmlctx->in->current[0]) {
                case '\n':
                    LY_IN_NEW_LINE(xmlctx->in);
                /* fallthrough */
                case ' ':
                case '\t':
                case '\r':
                    break;
                default:
                    ws = 0;
                    break;
                }
                xmlctx->in->current += parsed;
            }

            /* copy CDATA */
            memcpy(buf + len, xmlctx->in->current - u, u);
            len += u;

            /* move input skipping the end tag */
            xmlctx->in->current += ly_strlen_const("]]>");
        } else if (xmlctx->in->current[0] == endchar) {
            /* end of string */
            if (buf) {
                /* realloc exact size string */
                buf = ly_realloc(buf, len + 1);
                LY_CHECK_ERR_RET(!buf, LOGMEM(ctx), LY_EMEM);
                size = len + 1;

                /* set terminating NULL byte */
                buf[len] = '\0';
            }
            goto success;
        } else {
            switch (xmlctx->in->current[0]) {
            case '\n':
                LY_IN_NEW_LINE(xmlctx->in);
            /* fallthrough */
            case ' ':
            case '\t':
            case '\r':
                break;
            default:
                ws = 0;
                break;
            }

            /* parse one char */
            LY_CHECK_GOTO(lyxml_get_utf8(xmlctx, &c, &parsed), error);
            xmlctx->in->current += parsed;

            if (buf) {
                LY_CHECK_GOTO(lyxml_parse_value_use_buf(xmlctx, start, parsed, &buf, &len, &size), error);
                memcpy(buf + len, xmlctx->in->current - parsed, parsed);
                len += parsed;
            } else if (xmlctx->in->current - start > UINT32_MAX) {
                LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "XML value too long.");
                goto error;
            }
        }

        LY_CHECK_GOTO(lyxml_check_read(xmlctx, 1), error);
    }

    /* EOF reached before endchar */
    LOGVAL(ctx, NULL, LY_VCODE_EOF);

error:
    free(buf);
    return LY_EVALID;

success:
    if (buf) {
        *value = buf;
        *length = len;
        *dynamic = 1;
    } else {
        *value = (char *)start;
        *length = xmlctx->in->current - start;
        *dynamic = 0;
    }
    *ws_only = ws;

    return LY_SUCCESS;
}

/**
 * @brief Parse XML closing element and match it to a stored starting element.
 *
 * @param[in] xmlctx XML context to use.
 * @param[in] prefix Expected closing element prefix.
 * @param[in] prefix_len Length of @p prefix.
 * @param[in] name Expected closing element name.
 * @param[in] name_len Length of @p name.
 * @param[in] empty Whether we are parsing a special "empty" element (with joined starting and closing tag) with no value.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_close_element(struct lyxml_ctx *xmlctx, const char *prefix, uint32_t prefix_len, const char *name, uint32_t name_len,
        ly_bool empty)
{
    struct lyxml_elem *e;

    /* match opening and closing element tags */
    if (!xmlctx->elements.count) {
        LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "Stray closing element tag (\"%.*s\").", (int)name_len, name);
        return LY_EVALID;
    }

    e = (struct lyxml_elem *)xmlctx->elements.objs[xmlctx->elements.count - 1];
    if ((e->prefix_len != prefix_len) || (e->name_len != name_len) ||
            (prefix_len && strncmp(prefix, e->prefix, e->prefix_len)) || strncmp(name, e->name, e->name_len)) {
        LOGVAL(xmlctx->ctx, NULL, LYVE_SYNTAX, "Opening (\"%.*s%s%.*s\") and closing (\"%.*s%s%.*s\") elements tag mismatch.",
                (int)e->prefix_len, e->prefix ? e->prefix : "", e->prefix ? ":" : "", (int)e->name_len, e->name,
                (int)prefix_len, prefix ? prefix : "", prefix ? ":" : "", (int)name_len, name);
        return LY_EVALID;
    }

    /* opening and closing element tags matches, remove record from the opening tags list */
    ly_set_rm_index(&xmlctx->elements, xmlctx->elements.count - 1, free);

    /* remove also the namespaces connected with the element */
    lyxml_ns_rm(xmlctx);

    /* skip WS */
    LY_CHECK_RET(lyxml_skip_ws(xmlctx, NULL));

    /* special "<elem/>" element */
    LY_CHECK_RET(lyxml_check_read(xmlctx, 1));
    if (empty && (xmlctx->in->current[0] == '/')) {
        ++xmlctx->in->current;
    }

    /* parse closing tag */
    LY_CHECK_RET(lyxml_check_read(xmlctx, 1));
    if (xmlctx->in->current[0] != '>') {
        lyxml_logval_instrexp(xmlctx, "element tag termination ('>')");
        return LY_EVALID;
    }

    /* move after closing tag without checking for EOF */
    ++xmlctx->in->current;

    return LY_SUCCESS;
}

/**
 * @brief Store parsed opening element and parse any included namespaces.
 *
 * @param[in] xmlctx XML context to use.
 * @param[in] prefix Parsed starting element prefix.
 * @param[in] prefix_len Length of @p prefix.
 * @param[in] name Parsed starting element name.
 * @param[in] name_len Length of @p name.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_open_element(struct lyxml_ctx *xmlctx, const char *prefix, uint32_t prefix_len, const char *name, uint32_t name_len)
{
    LY_ERR ret = LY_SUCCESS;
    struct lyxml_elem *e;
    const char *prev_input;
    uint64_t prev_line;
    char *value;
    uint32_t value_len;
    ly_bool ws_only, dynamic, is_ns, is_eof;
    uint32_t c, parsed;

    /* store element opening tag information */
    e = malloc(sizeof *e);
    LY_CHECK_ERR_RET(!e, LOGMEM(xmlctx->ctx), LY_EMEM);
    e->name = name;
    e->prefix = prefix;
    e->name_len = name_len;
    e->prefix_len = prefix_len;

    LY_CHECK_RET(ly_set_add(&xmlctx->elements, e, 1, NULL));
    if (xmlctx->elements.count > LY_MAX_BLOCK_DEPTH) {
        LOGERR(xmlctx->ctx, LY_EINVAL, "Maximum number %d of open elements has been exceeded.", LY_MAX_BLOCK_DEPTH);
        return LY_EINVAL;
    }

    /* skip WS */
    lyxml_skip_ws(xmlctx, &is_eof);

    /* parse and store all namespaces */
    prev_input = xmlctx->in->current;
    prev_line = xmlctx->in->line;
    is_ns = 1;
    while (!is_eof && (xmlctx->in->current[0] != '\0')) {
        /* check first char */
        LY_CHECK_GOTO(ret = lyxml_get_utf8(xmlctx, &c, &parsed), cleanup)
        if (!is_xmlqnamestartchar(c)) {
            break;
        }

        /* parse attribute name */
        LY_CHECK_GOTO(ret = lyxml_parse_qname(xmlctx, &prefix, &prefix_len, &name, &name_len), cleanup);

        /* parse the value */
        LY_CHECK_GOTO(ret = lyxml_next_attr_content(xmlctx, (const char **)&value, &value_len, &ws_only, &dynamic), cleanup);

        /* store every namespace */
        if ((prefix && !ly_strncmp("xmlns", prefix, prefix_len)) || (!prefix && !ly_strncmp("xmlns", name, name_len))) {
            ret = lyxml_ns_add(xmlctx, prefix ? name : NULL, prefix ? name_len : 0,
                    dynamic ? value : strndup(value, value_len));
            dynamic = 0;
            LY_CHECK_GOTO(ret, cleanup);
        } else {
            /* not a namespace */
            is_ns = 0;
        }
        if (dynamic) {
            free(value);
        }

        /* skip WS */
        lyxml_skip_ws(xmlctx, &is_eof);

        if (is_ns) {
            /* we can actually skip all the namespaces as there is no reason to parse them again */
            prev_input = xmlctx->in->current;
            prev_line = xmlctx->in->line;
        }
    }

cleanup:
    if (!ret) {
        xmlctx->in->current = prev_input;
        xmlctx->in->line = prev_line;
    }
    return ret;
}

/**
 * @brief Move parser to the attribute content and parse it.
 *
 * @param[in] xmlctx XML context to use.
 * @param[out] value Parsed attribute value.
 * @param[out] value_len Length of @p value.
 * @param[out] ws_only Whether the value is empty/white-spaces only.
 * @param[out] dynamic Whether the value was dynamically allocated.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_next_attr_content(struct lyxml_ctx *xmlctx, const char **value, uint32_t *value_len, ly_bool *ws_only, ly_bool *dynamic)
{
    char quot;

    /* skip WS */
    LY_CHECK_RET(lyxml_skip_ws(xmlctx, NULL));

    /* skip '=' */
    if (xmlctx->in->current[0] == '\0') {
        LOGVAL(xmlctx->ctx, NULL, LY_VCODE_EOF);
        return LY_EVALID;
    } else if (xmlctx->in->current[0] != '=') {
        lyxml_logval_instrexp(xmlctx, "'='");
        return LY_EVALID;
    }
    ++xmlctx->in->current;

    /* skip WS */
    LY_CHECK_RET(lyxml_skip_ws(xmlctx, NULL));

    /* find quotes */
    if (xmlctx->in->current[0] == '\0') {
        LOGVAL(xmlctx->ctx, NULL, LY_VCODE_EOF);
        return LY_EVALID;
    } else if ((xmlctx->in->current[0] != '\'') && (xmlctx->in->current[0] != '\"')) {
        lyxml_logval_instrexp(xmlctx, "either single or double quotation mark");
        return LY_EVALID;
    }

    /* remember quote */
    quot = xmlctx->in->current[0];
    ++xmlctx->in->current;

    /* parse attribute value */
    LY_CHECK_RET(lyxml_parse_value(xmlctx, quot, (char **)value, value_len, ws_only, dynamic));

    /* move after ending quote (without checking for EOF) */
    ++xmlctx->in->current;

    return LY_SUCCESS;
}

/**
 * @brief Move parser to the next attribute and parse it.
 *
 * @param[in] xmlctx XML context to use.
 * @param[out] prefix Parsed attribute prefix.
 * @param[out] prefix_len Length of @p prefix.
 * @param[out] name Parsed attribute name.
 * @param[out] name_len Length of @p name.
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_next_attribute(struct lyxml_ctx *xmlctx, const char **prefix, uint32_t *prefix_len, const char **name,
        uint32_t *name_len)
{
    char *value;
    uint32_t c, parsed, n;
    ly_bool ws_only, dynamic;

    /* skip WS */
    LY_CHECK_RET(lyxml_skip_ws(xmlctx, NULL));

    /* parse only possible attributes */
    while ((xmlctx->in->current[0] != '>') && (xmlctx->in->current[0] != '/')) {
        if (xmlctx->in->current[0] == '\0') {
            LOGVAL(xmlctx->ctx, NULL, LY_VCODE_EOF);
            return LY_EVALID;
        }

        /* check next char */
        LY_CHECK_RET(lyxml_get_utf8(xmlctx, &c, &parsed));
        if (!is_xmlqnamestartchar(c)) {
            lyxml_logval_instrexp(xmlctx, "element tag end ('>' or '/>') or an attribute");
            return LY_EVALID;
        }

        /* parse attribute name */
        LY_CHECK_RET(lyxml_parse_qname(xmlctx, prefix, prefix_len, name, name_len));

        if ((!*prefix || ly_strncmp("xmlns", *prefix, *prefix_len)) && (*prefix || ly_strncmp("xmlns", *name, *name_len))) {
            /* standard attribute */
            break;
        }

        /* namespace, skip it */
        LY_CHECK_RET(lyxml_next_attr_content(xmlctx, (const char **)&value, &n, &ws_only, &dynamic));
        if (dynamic) {
            free(value);
        }

        /* skip WS */
        LY_CHECK_RET(lyxml_skip_ws(xmlctx, NULL));
    }

    return LY_SUCCESS;
}

/**
 * @brief Move parser to the next element and parse it.
 *
 * @param[in] xmlctx XML context to use.
 * @param[out] prefix Parsed element prefix.
 * @param[out] prefix_len Length of @p prefix.
 * @param[out] name Parse element name.
 * @param[out] name_len Length of @p name.
 * @param[out] closing Flag if the element is closing (includes '/').
 * @return LY_ERR value.
 */
static LY_ERR
lyxml_next_element(struct lyxml_ctx *xmlctx, const char **prefix, uint32_t *prefix_len, const char **name, uint32_t *name_len,
        ly_bool *closing)
{
    /* skip WS until EOF or after opening tag '<' */
    LY_CHECK_RET(lyxml_skip_until_end_or_after_otag(xmlctx));

    if (ly_in_check_read(xmlctx->in, 1) || (xmlctx->in->current[0] == '\0')) {
        /* set return values */
        *prefix = *name = NULL;
        *prefix_len = *name_len = 0;
        return LY_SUCCESS;
    }

    if (xmlctx->in->current[0] == '/') {
        ++xmlctx->in->current;
        *closing = 1;
    } else {
        *closing = 0;
    }

    /* skip WS */
    LY_CHECK_RET(lyxml_skip_ws(xmlctx, NULL));

    /* parse element name */
    LY_CHECK_RET(lyxml_parse_qname(xmlctx, prefix, prefix_len, name, name_len));

    return LY_SUCCESS;
}

LY_ERR
lyxml_ctx_new(const struct ly_ctx *ctx, struct ly_in *in, struct lyxml_ctx **xmlctx_p)
{
    LY_ERR ret = LY_SUCCESS;
    struct lyxml_ctx *xmlctx;
    ly_bool closing = 0;

    /* new context */
    xmlctx = calloc(1, sizeof *xmlctx);
    LY_CHECK_ERR_RET(!xmlctx, LOGMEM(ctx), LY_EMEM);
    xmlctx->ctx = ctx;
    xmlctx->in = in;

    ly_log_location(NULL, NULL, in);

    /* parse next element, if any */
    LY_CHECK_GOTO(ret = lyxml_next_element(xmlctx, &xmlctx->prefix, &xmlctx->prefix_len, &xmlctx->name,
            &xmlctx->name_len, &closing), cleanup);

    if (ly_in_check_read(xmlctx->in, 1) || (xmlctx->in->current[0] == '\0')) {
        /* update status */
        xmlctx->status = LYXML_END;
    } else if (closing) {
        LOGVAL(ctx, NULL, LYVE_SYNTAX, "Stray closing element tag (\"%.*s\").", (int)xmlctx->name_len, xmlctx->name);
        ret = LY_EVALID;
        goto cleanup;
    } else {
        /* open an element, also parses all enclosed namespaces */
        LY_CHECK_GOTO(ret = lyxml_open_element(xmlctx, xmlctx->prefix, xmlctx->prefix_len, xmlctx->name, xmlctx->name_len),
                cleanup);

        /* update status */
        xmlctx->status = LYXML_ELEMENT;
    }

cleanup:
    if (ret) {
        lyxml_ctx_free(xmlctx);
    } else {
        *xmlctx_p = xmlctx;
    }
    return ret;
}

LY_ERR
lyxml_ctx_next(struct lyxml_ctx *xmlctx)
{
    LY_ERR ret = LY_SUCCESS;
    ly_bool closing = 0;
    struct lyxml_elem *e;

    /* if the value was not used, free it */
    if (((xmlctx->status == LYXML_ELEM_CONTENT) || (xmlctx->status == LYXML_ATTR_CONTENT)) && xmlctx->dynamic) {
        free((char *)xmlctx->value);
        xmlctx->value = NULL;
        xmlctx->dynamic = 0;
    }

    switch (xmlctx->status) {
    case LYXML_ELEM_CONTENT:
        /* content |</elem> */

        /* handle special case when empty content for "<elem/>" was returned */
        LY_CHECK_GOTO(ret = lyxml_check_read(xmlctx, 1), cleanup);
        if (xmlctx->in->current[0] == '/') {
            assert(xmlctx->elements.count);
            e = (struct lyxml_elem *)xmlctx->elements.objs[xmlctx->elements.count - 1];

            /* close the element (parses closing tag) */
            ret = lyxml_close_element(xmlctx, e->prefix, e->prefix_len, e->name, e->name_len, 1);
            LY_CHECK_GOTO(ret, cleanup);

            /* update status */
            xmlctx->status = LYXML_ELEM_CLOSE;
            break;
        }
    /* fall through */
    case LYXML_ELEM_CLOSE:
        /* </elem>| <elem2>* */

        /* parse next element, if any */
        ret = lyxml_next_element(xmlctx, &xmlctx->prefix, &xmlctx->prefix_len, &xmlctx->name, &xmlctx->name_len, &closing);
        LY_CHECK_GOTO(ret, cleanup);

        if (ly_in_check_read(xmlctx->in, 1) || (xmlctx->in->current[0] == '\0')) {
            /* update status */
            xmlctx->status = LYXML_END;
        } else if (closing) {
            /* close an element (parses also closing tag) */
            ret = lyxml_close_element(xmlctx, xmlctx->prefix, xmlctx->prefix_len, xmlctx->name, xmlctx->name_len, 0);
            LY_CHECK_GOTO(ret, cleanup);

            /* update status */
            xmlctx->status = LYXML_ELEM_CLOSE;
        } else {
            /* open an element, also parses all enclosed namespaces */
            ret = lyxml_open_element(xmlctx, xmlctx->prefix, xmlctx->prefix_len, xmlctx->name, xmlctx->name_len);
            LY_CHECK_GOTO(ret, cleanup);

            /* update status */
            xmlctx->status = LYXML_ELEMENT;
        }
        break;

    case LYXML_ELEMENT:
    /* <elem| attr='val'* > content  */
    case LYXML_ATTR_CONTENT:
        /* attr='val'| attr='val'* > content */

        /* parse attribute name, if any */
        ret = lyxml_next_attribute(xmlctx, &xmlctx->prefix, &xmlctx->prefix_len, &xmlctx->name, &xmlctx->name_len);
        LY_CHECK_GOTO(ret, cleanup);

        if (xmlctx->in->current[0] == '>') {
            /* no attributes but a closing tag */
            ++xmlctx->in->current;
            if (ly_in_check_read(xmlctx->in, 1) || (xmlctx->in->current[0] == '\0')) {
                LOGVAL(xmlctx->ctx, NULL, LY_VCODE_EOF);
                ret = LY_EVALID;
                goto cleanup;
            }

            /* parse element content */
            ret = lyxml_parse_value(xmlctx, '<', (char **)&xmlctx->value, &xmlctx->value_len, &xmlctx->ws_only,
                    &xmlctx->dynamic);
            LY_CHECK_GOTO(ret, cleanup);

            if (!xmlctx->value_len) {
                /* empty value should by alocated staticaly, but check for in any case */
                if (xmlctx->dynamic) {
                    free((char *) xmlctx->value);
                }
                /* use empty value, easier to work with */
                xmlctx->value = "";
                xmlctx->dynamic = 0;
            }

            /* update status */
            xmlctx->status = LYXML_ELEM_CONTENT;
        } else if (xmlctx->in->current[0] == '/') {
            /* no content but we still return it */
            xmlctx->value = "";
            xmlctx->value_len = 0;
            xmlctx->ws_only = 1;
            xmlctx->dynamic = 0;

            /* update status */
            xmlctx->status = LYXML_ELEM_CONTENT;
        } else {
            /* update status */
            xmlctx->status = LYXML_ATTRIBUTE;
        }
        break;

    case LYXML_ATTRIBUTE:
        /* attr|='val' */

        /* skip formatting and parse value */
        ret = lyxml_next_attr_content(xmlctx, &xmlctx->value, &xmlctx->value_len, &xmlctx->ws_only, &xmlctx->dynamic);
        LY_CHECK_GOTO(ret, cleanup);

        /* update status */
        xmlctx->status = LYXML_ATTR_CONTENT;
        break;

    case LYXML_END:
        /* </elem>   |EOF */
        /* nothing to do */
        break;
    }

cleanup:
    if (ret) {
        /* invalidate context */
        xmlctx->status = LYXML_END;
    }
    return ret;
}

LY_ERR
lyxml_ctx_peek(struct lyxml_ctx *xmlctx, enum LYXML_PARSER_STATUS *next)
{
    LY_ERR ret = LY_SUCCESS;
    const char *prefix, *name, *prev_input;
    uint32_t prefix_len, name_len;
    ly_bool closing = 0;

    prev_input = xmlctx->in->current;

    switch (xmlctx->status) {
    case LYXML_ELEM_CONTENT:
        if (!ly_in_check_read(xmlctx->in, 1) && (xmlctx->in->current[0] == '/')) {
            *next = LYXML_ELEM_CLOSE;
            break;
        }
    /* fall through */
    case LYXML_ELEM_CLOSE:
        /* parse next element, if any */
        ret = lyxml_next_element(xmlctx, &prefix, &prefix_len, &name, &name_len, &closing);
        LY_CHECK_GOTO(ret, cleanup);

        if (ly_in_check_read(xmlctx->in, 1) || (xmlctx->in->current[0] == '\0')) {
            *next = LYXML_END;
        } else if (closing) {
            *next = LYXML_ELEM_CLOSE;
        } else {
            *next = LYXML_ELEMENT;
        }
        break;
    case LYXML_ELEMENT:
    case LYXML_ATTR_CONTENT:
        /* parse attribute name, if any */
        ret = lyxml_next_attribute(xmlctx, &prefix, &prefix_len, &name, &name_len);
        LY_CHECK_GOTO(ret, cleanup);

        if ((xmlctx->in->current[0] == '>') || (xmlctx->in->current[0] == '/')) {
            *next = LYXML_ELEM_CONTENT;
        } else {
            *next = LYXML_ATTRIBUTE;
        }
        break;
    case LYXML_ATTRIBUTE:
        *next = LYXML_ATTR_CONTENT;
        break;
    case LYXML_END:
        *next = LYXML_END;
        break;
    }

cleanup:
    xmlctx->in->current = prev_input;
    return ret;
}

/**
 * @brief Free all namespaces in XML context.
 *
 * @param[in] xmlctx XML context to use.
 */
static void
lyxml_ns_rm_all(struct lyxml_ctx *xmlctx)
{
    struct lyxml_ns *ns;
    uint32_t i;

    for (i = 0; i < xmlctx->ns.count; ++i) {
        ns = xmlctx->ns.objs[i];

        free(ns->prefix);
        free(ns->uri);
        free(ns);
    }
    ly_set_erase(&xmlctx->ns, NULL);
}

void
lyxml_ctx_free(struct lyxml_ctx *xmlctx)
{
    if (!xmlctx) {
        return;
    }

    ly_log_location_revert(0, 0, 1);

    if (((xmlctx->status == LYXML_ELEM_CONTENT) || (xmlctx->status == LYXML_ATTR_CONTENT)) && xmlctx->dynamic) {
        free((char *)xmlctx->value);
    }
    ly_set_erase(&xmlctx->elements, free);
    lyxml_ns_rm_all(xmlctx);
    free(xmlctx);
}

/**
 * @brief Duplicate an XML element.
 *
 * @param[in] elem Element to duplicate.
 * @return Element duplicate.
 * @return NULL on error.
 */
static struct lyxml_elem *
lyxml_elem_dup(const struct lyxml_elem *elem)
{
    struct lyxml_elem *dup;

    dup = malloc(sizeof *dup);
    LY_CHECK_ERR_RET(!dup, LOGMEM(NULL), NULL);

    memcpy(dup, elem, sizeof *dup);

    return dup;
}

/**
 * @brief Duplicate an XML namespace.
 *
 * @param[in] ns Namespace to duplicate.
 * @return Namespace duplicate.
 * @return NULL on error.
 */
static struct lyxml_ns *
lyxml_ns_dup(const struct lyxml_ns *ns)
{
    struct lyxml_ns *dup;

    dup = malloc(sizeof *dup);
    LY_CHECK_ERR_RET(!dup, LOGMEM(NULL), NULL);

    if (ns->prefix) {
        dup->prefix = strdup(ns->prefix);
        LY_CHECK_ERR_RET(!dup->prefix, LOGMEM(NULL); free(dup), NULL);
    } else {
        dup->prefix = NULL;
    }
    dup->uri = strdup(ns->uri);
    LY_CHECK_ERR_RET(!dup->uri, LOGMEM(NULL); free(dup->prefix); free(dup), NULL);
    dup->depth = ns->depth;

    return dup;
}

LY_ERR
lyxml_ctx_backup(struct lyxml_ctx *xmlctx, struct lyxml_ctx *backup)
{
    uint32_t i;

    /* first make shallow copy */
    memcpy(backup, xmlctx, sizeof *backup);

    if ((xmlctx->status == LYXML_ELEM_CONTENT) && xmlctx->dynamic) {
        /* it was backed up, do not free */
        xmlctx->dynamic = 0;
    }

    /* backup in */
    backup->b_current = xmlctx->in->current;
    backup->b_line = xmlctx->in->line;

    /* duplicate elements */
    backup->elements.objs = malloc(xmlctx->elements.size * sizeof(struct lyxml_elem));
    LY_CHECK_ERR_RET(!backup->elements.objs, LOGMEM(xmlctx->ctx), LY_EMEM);
    for (i = 0; i < xmlctx->elements.count; ++i) {
        backup->elements.objs[i] = lyxml_elem_dup(xmlctx->elements.objs[i]);
        LY_CHECK_RET(!backup->elements.objs[i], LY_EMEM);
    }

    /* duplicate ns */
    backup->ns.objs = malloc(xmlctx->ns.size * sizeof(struct lyxml_ns));
    LY_CHECK_ERR_RET(!backup->ns.objs, LOGMEM(xmlctx->ctx), LY_EMEM);
    for (i = 0; i < xmlctx->ns.count; ++i) {
        backup->ns.objs[i] = lyxml_ns_dup(xmlctx->ns.objs[i]);
        LY_CHECK_RET(!backup->ns.objs[i], LY_EMEM);
    }

    return LY_SUCCESS;
}

void
lyxml_ctx_restore(struct lyxml_ctx *xmlctx, struct lyxml_ctx *backup)
{
    if (((xmlctx->status == LYXML_ELEM_CONTENT) || (xmlctx->status == LYXML_ATTR_CONTENT)) && xmlctx->dynamic) {
        /* free dynamic value */
        free((char *)xmlctx->value);
    }

    /* free elements */
    ly_set_erase(&xmlctx->elements, free);

    /* free ns */
    lyxml_ns_rm_all(xmlctx);

    /* restore in */
    xmlctx->in->current = backup->b_current;
    xmlctx->in->line = backup->b_line;
    backup->in = xmlctx->in;

    /* restore backup */
    memcpy(xmlctx, backup, sizeof *xmlctx);
}

LY_ERR
lyxml_dump_text(struct ly_out *out, const char *text, ly_bool attribute)
{
    LY_ERR ret;

    if (!text) {
        return 0;
    }

    for (uint64_t u = 0; text[u]; u++) {
        switch (text[u]) {
        case '&':
            ret = ly_print_(out, "&amp;");
            break;
        case '<':
            ret = ly_print_(out, "&lt;");
            break;
        case '>':
            /* not needed, just for readability */
            ret = ly_print_(out, "&gt;");
            break;
        case '"':
            if (attribute) {
                ret = ly_print_(out, "&quot;");
                break;
            }
        /* fall through */
        default:
            ret = ly_write_(out, &text[u], 1);
            break;
        }
        LY_CHECK_RET(ret);
    }

    return LY_SUCCESS;
}

LY_ERR
lyxml_value_compare(const struct ly_ctx *ctx1, const char *value1, void *val_prefix_data1,
        const struct ly_ctx *ctx2, const char *value2, void *val_prefix_data2)
{
    const char *value1_iter, *value2_iter;
    const char *value1_next, *value2_next;
    uint32_t value1_len, value2_len;
    ly_bool is_prefix1, is_prefix2;
    const struct lys_module *mod1, *mod2;
    LY_ERR ret;

    if (!value1 && !value2) {
        return LY_SUCCESS;
    }
    if ((value1 && !value2) || (!value1 && value2)) {
        return LY_ENOT;
    }

    if (!ctx2) {
        ctx2 = ctx1;
    }

    ret = LY_SUCCESS;
    for (value1_iter = value1, value2_iter = value2;
            value1_iter && value2_iter;
            value1_iter = value1_next, value2_iter = value2_next) {
        if ((ret = ly_value_prefix_next(value1_iter, NULL, &value1_len, &is_prefix1, &value1_next))) {
            break;
        }
        if ((ret = ly_value_prefix_next(value2_iter, NULL, &value2_len, &is_prefix2, &value2_next))) {
            break;
        }

        if (is_prefix1 != is_prefix2) {
            ret = LY_ENOT;
            break;
        }

        if (!is_prefix1) {
            if (value1_len != value2_len) {
                ret = LY_ENOT;
                break;
            }
            if (strncmp(value1_iter, value2_iter, value1_len)) {
                ret = LY_ENOT;
                break;
            }
            continue;
        }

        mod1 = mod2 = NULL;
        if (val_prefix_data1) {
            /* find module of the first prefix, if any */
            mod1 = ly_resolve_prefix(ctx1, value1_iter, value1_len, LY_VALUE_XML, val_prefix_data1);
        }
        if (val_prefix_data2) {
            mod2 = ly_resolve_prefix(ctx2, value2_iter, value2_len, LY_VALUE_XML, val_prefix_data2);
        }
        if (!mod1 || !mod2) {
            /* not a prefix or maps to different namespaces */
            ret = LY_ENOT;
            break;
        }

        if (mod1->ctx == mod2->ctx) {
            /* same contexts */
            if ((mod1->name != mod2->name) || (mod1->revision != mod2->revision)) {
                ret = LY_ENOT;
                break;
            }
        } else {
            /* different contexts */
            if (strcmp(mod1->name, mod2->name)) {
                ret = LY_ENOT;
                break;
            }

            if (mod1->revision || mod2->revision) {
                if (!mod1->revision || !mod2->revision) {
                    ret = LY_ENOT;
                    break;
                }
                if (strcmp(mod1->revision, mod2->revision)) {
                    ret = LY_ENOT;
                    break;
                }
            }
        }
    }

    if (value1_iter || value2_iter) {
        ret = LY_ENOT;
    }

    return ret;
}
