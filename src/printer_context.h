/**
 * @file printer_context.h
 * @author Michal Vasko <mvasko@cesnet.cz>
 * @brief Internal functions for context printer.
 *
 * Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * This source code is licensed under BSD 3-Clause License (the "License").
 * You may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     https://opensource.org/licenses/BSD-3-Clause
 */

#ifndef LY_PRINTER_CONTEXT_H_
#define LY_PRINTER_CONTEXT_H_

#include <stdint.h>

#include "ly_common.h"

struct ly_ctx;
struct ly_ctxp_ctx;
struct ly_ht;
struct lysc_ext_substmt;

struct ctxp_ht_ref {
    const void *orig_addr;  /**< address of the shared structure to be printed */
    const void *ctx_addr;   /**< context address of the printed shared structure */
};

/**
 * @brief Get the size of the printed context with all the nested structures.
 *
 * @param[in] ctx Context to print.
 * @param[in,out] ref_ht Hash table with printed addresses of all the shared structures, can be added to.
 * @param[in,out] size Resulting size of @p ctx, is added to.
 */
void ly_ctxp_context_size(const struct ly_ctx *ctx, struct ly_ht *ref_ht, int *size);

/**
 * @brief Get the size of the compiled substatements storage of a compiled extension instance for serialization.
 *
 * @param[in] substmts Substatements to examine.
 * @param[in,out] ref_ht Hash table with printed addresses of all the shared structures, can be added to.
 * @return Total size of compiled substatements storage.
 */
int ly_ctxp_ext_stmts_storage_size(const struct lysc_ext_substmt *substmts, struct ly_ht *ref_ht);

/**
 * @brief Allocate a serialized data chunk in the mapped memory.
 *
 * @param[in] size Real size of the data.
 * @param[in,out] pc Context for printing YANG context.
 * @param[out] ptr Allocated data chunk, stored in @p pc->ptr_set and must be address of a pointer to the printed context.
 * @return Allocated data chunk, use if @p ptr is NULL and is not stored in @p pc->ptr_set.
 */
void *ly_ctxp_alloc(uint32_t size, struct ly_ctxp_ctx *pc, void **ptr);

/**
 * @brief Get the printed address of a shared structure in the printed context.
 *
 * @param[in] orig_addr Address of the shared structure in the original context.
 * @param[in] ignore_not_found Whether it is expected an address may not be found.
 * @param[in,out] pc Context for printing YANG context.
 * @param[out] ptr Pointer to the found printed address, set to NULL if not found.
 */
void ly_ctxp_ref_ht_get(const void *orig_addr, ly_bool ignore_not_found, struct ly_ctxp_ctx *pc, void **ptr);

/**
 * @brief Add the printed address of a shared structure.
 *
 * @param[in] orig_addr Address of the shared structure to in the original context.
 * @param[in] ctx_addr Address in the context of the printed shared structure.
 * @param[in,out] ref_ht Hash table with pairs of addresses of shared structures to be printed and their printed
 * addresses, is added to.
 * @return LY_ERR value.
 */
LY_ERR ly_ctxp_ref_ht_add(const void *orig_addr, const void *ctx_addr, struct ly_ht *ref_ht);

/**
 * @brief Assign a reference in the printed context to a structure in the printed context.
 *
 * @param[in] ctx_addr Address of the structure to assign.
 * @param[in,out] pc Context for printing YANG context.
 * @param[out] ptr Pointer to the reference to assign.
 */
void ly_ctxp_ptr_ref_add(const void *ctx_addr, struct ly_ctxp_ctx *pc, void **ptr);

/**
 * @brief Print context structure with all nested structures into a memory chunk.
 *
 * @param[in] orig_ctx Context to print.
 * @param[in,out] pc Context for printing YANG context.
 */
void ly_ctxp_context_print(const struct ly_ctx *orig_ctx, struct ly_ctxp_ctx *pc);

/**
 * @brief Print the compiled substatements storage of a compiled extension instance.
 *
 * @param[in] orig_substmts Extension instance substatements to print.
 * @param[in,out] substmts Printed extension instance substatements with storage pointers to modify.
 * @param[in,out] pc Context for printing YANG context.
 * @return LY_SUCCESS on success;
 * @return LY_ERR on error.
 */
LY_ERR ly_ctxp_ext_stmts_storage_print(const struct lysc_ext_substmt *orig_substmts, struct lysc_ext_substmt *substmts,
        struct ly_ctxp_ctx *pc);

#endif /* LY_PRINTER_CONTEXT_H_ */
