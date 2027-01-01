// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// M6.6 private record. Fixed LE words, no pointers to follow in the reader.
// Keep the on-disk ABI in sync with probe.py. Word 127 is CRC32 of words 0..126.
#pragma once
typedef unsigned long long M66Word;
typedef struct { M66Word v[128]; } M66Record;
#define M66_SIGNATURE 0x31474f4c363653ULL
#define M66_MMIO 0x15480000u
#define M66_SLOTS 16
#define M66_MARKER "SURFACE-2076-M66-V1"
// Bit 0 validates the original SMMU aperture. Bit 1 in an EFI record
// qualifies Page 1 and its producer/consumer sample in the phase-local word
// M66_cursors. Kernel/exit records still use that word for command cursors.
#define M66_PAGE1_CHECKED 2U
enum M66Field {
    M66_magic, M66_phase, M66_session, M66_sequence, M66_elapsed_us, M66_result,
    M66_el, M66_frequency, M66_hcr, M66_sctlr, M66_tcr, M66_mair,
    M66_board, M66_fabric, M66_mcfg_count, M66_ecam, M66_bus_first, M66_bus_last,
    M66_iort_count, M66_rid_start, M66_rid_count, M66_sid_start, M66_sid, M66_smmu,
    M66_segment, M66_rid, M66_device, M66_class, M66_command, M66_pm,
    M66_bar_lo, M66_bar_hi, M66_bridge, M66_buses, M66_mem, M66_prefetch,
    M66_prefetch_base_hi, M66_prefetch_limit_hi, M66_link, M66_pci, M66_window,
    M66_mmio_par, M66_mmio_kind, M66_mmio_attributes, M66_idr0, M66_idr1, M66_idr5,
    M66_cr0, M66_ack, M66_gbpa, M66_gerror, M66_gerrorn,
    M66_strtab, M66_strcfg, M66_cmdq, M66_producer, M66_consumer,
    M66_parent, M66_ste_address, M66_ste0, M66_ste1, M66_ste2, M66_ste3,
    M66_ste4, M66_ste5, M66_ste6, M66_ste7, M66_vmid, M66_tg, M66_sl, M66_t0, M66_ps,
    M66_root, M66_root_bytes, M66_root_kind, M66_root_base, M66_root_span, M66_root_flags,
    M66_root_par, M66_root_last_par, M66_root_attr_status, M66_root_attributes,
    M66_pool, M66_pool_bytes, M66_checked, M66_tables, M66_level, M66_iova, M66_output,
    M66_l1, M66_l2, M66_l3, M66_s2ap, M66_af, M66_attr, M66_fault_pa, M66_fault_bytes,
    M66_fault_kind, M66_fault_rights, M66_fault_reason, M66_stable, M66_duration_us,
    M66_file_result, M66_file_us, M66_efi_crc, M66_map_count, M66_sealed,
    M66_efi_result, M66_final_root_kind, M66_final_root_base, M66_final_root_span,
    M66_final_root_flags, M66_final_attempt, M66_mmio_checked, M66_ste_read,
    M66_bridge_read, M66_pool_kind, M66_root_last_kind, M66_root_last_flags,
    M66_measurement_us, M66_root_pages, M66_mmio_status,
    // r10 uses the five formerly zero words. Older records remain readable.
    M66_iort_policy, M66_revision, M66_edges, M66_cursors, M66_exit_info, M66_end
};
typedef char M66RecordFits[(sizeof(M66Record)==1024 && M66_end<=127) ? 1 : -1];
enum M66Result {
    M66_Skipped, M66_NoRoute, M66_NoDevice, M66_NoMap, M66_NoMmio,
    M66_Inactive, M66_BadConfig, M66_ParentDenied, M66_NoLeaf, M66_SteDenied,
    M66_OtherMode, M66_Unsupported, M66_NoPool, M66_Denied, M66_Absent,
    M66_BadEntry, M66_Permission, M66_NonIdentity, M66_Budget, M66_Changed,
    M66_Identity
};
static inline unsigned M66Crc(const M66Record *r)
{
    const unsigned char *p=(const unsigned char *)r;
    unsigned x=~0u;
    for (unsigned i=0;i<127*8;++i) {
        x^=p[i];
        for (unsigned j=0;j<8;++j) x=(x>>1)^(0xedb88320u & (0u-(x&1)));
    }
    return ~x;
}
static inline int M66Valid(const M66Record *r,unsigned phase)
{
    return r->v[M66_magic]==M66_SIGNATURE && r->v[M66_phase]==phase &&
           r->v[M66_session] && M66Crc(r)==r->v[127];
}
