/*
 * The per-CPU TranslationBlock jump cache.
 *
 *  Copyright (c) 2003 Fabrice Bellard
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef ACCEL_TCG_TB_JMP_CACHE_H
#define ACCEL_TCG_TB_JMP_CACHE_H

#include "qemu/rcu.h"
#include "exec/cpu-common.h"

#define TB_JMP_CACHE_BITS 12
#define TB_JMP_CACHE_SIZE (1 << TB_JMP_CACHE_BITS)

#if !defined(CONFIG_USER_ONLY) && (defined(_WIN64) || \
    (defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__))))
#define TCG_MIXED_PAGE_WRITES 1
/* One bitmap of aligned starting offsets per MMU operation and group.
 * Descriptor addresses are stable. No TLB entry, RAM or TB is retained. */
typedef struct TBStoreHint {
    uint64_t addr;
    uint32_t allowed;
    uintptr_t write_tag;
    unsigned oi;
    unsigned long bit;
    struct CPUTLBDescFast *fast;
    struct CPUTLBDesc *desc;
    uintptr_t entry_offset;
    uintptr_t full_offset;
    uintptr_t tlb_mask;
    uint64_t xlat_offset;
    const uint64_t *coverage;
    uint64_t mask, expected;
    const unsigned long *vga, *migration, *code;
} TBStoreHint;

/* Permanent addresses only. Translations, dirty flags and TLB mappings
 * are checked afresh at each store. Never cache a host RAM mapping. */
typedef struct TBWritePage {
    uint64_t index;
    struct PageDesc *desc;
    const uint64_t *lines;
    const uint64_t *data_bytes;
    const unsigned long *vga;
    const unsigned long *migration;
    const unsigned long *code;
} TBWritePage;
#endif

/* Only the owning vCPU accesses these translation-length hints. */
#define TB_IO_HINT_COUNT 1024
typedef struct TBIOHint {
    uint64_t phys_pc;
    unsigned limit;
} TBIOHint;

/*
 * Invalidated in parallel; all accesses to 'tb' must be atomic.
 * A valid entry is read/written by a single CPU, therefore there is
 * no need for qatomic_rcu_read() and pc is always consistent with a
 * non-NULL value of 'tb'.  Strictly speaking pc is only needed for
 * CF_PCREL, but it's used always for simplicity.
 */
typedef struct CPUJumpCache {
    struct rcu_head rcu;
    struct {
        TranslationBlock *tb;
        vaddr pc;
    } array[TB_JMP_CACHE_SIZE];
#if (defined(_WIN64) || (defined(__linux__) && defined(__x86_64__))) && !defined(CONFIG_USER_ONLY)
    /* A second, cold way for the single-threaded fixed-PC A32 case.
     * Absolute translations already contain their full virtual PC.
     * Keep the primary array layout used by generated code unchanged. */
    TranslationBlock *victim[TB_JMP_CACHE_SIZE];
    /*
     * Owned by the vCPU, like array[].pc. Each bit means that a page
     * with this fingerprint may be present in one of the group's ways.
     * Cross-thread TB invalidation only removes entries. It never resets
     * the filter, so it can only leave harmless false positives.
     */
    uint64_t pages[1 << (TB_JMP_CACHE_BITS / 2)];
#endif
#ifdef TCG_MIXED_PAGE_WRITES
    TBWritePage write_page[32];
#endif
#ifndef CONFIG_USER_ONLY
    TBIOHint io_hint[TB_IO_HINT_COUNT];
#ifdef TCG_MIXED_PAGE_WRITES
    /* No guest mappings here. Cache only arithmetic and permanent
     * metadata addresses for a repeated aligned store. */
    TBStoreHint store_hint[4][4];
#endif
#endif
} CPUJumpCache;

#if (defined(_WIN64) || (defined(__linux__) && defined(__x86_64__))) && !defined(CONFIG_USER_ONLY)
static inline uint64_t tb_jmp_page_bit(vaddr pc)
{
    /* Bits independent of the group hash for 4 KiB pages. */
    return UINT64_C(1) << (((pc >> 18) ^ (pc >> 24)) & 63);
}
#endif

static inline void tb_jmp_cache_clear_slot(CPUJumpCache *jc, unsigned h)
{
    qatomic_set(&jc->array[h].tb, NULL);
#if (defined(_WIN64) || (defined(__linux__) && defined(__x86_64__))) && !defined(CONFIG_USER_ONLY)
    qatomic_set(&jc->victim[h], NULL);
#endif
}

#endif /* ACCEL_TCG_TB_JMP_CACHE_H */
