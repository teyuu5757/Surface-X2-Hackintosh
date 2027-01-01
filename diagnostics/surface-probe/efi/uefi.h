// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Subset of UEFI 2.11, AArch64 ABI. Unused protocol slots deliberately opaque.
#ifndef PROBE_UEFI_H
#define PROBE_UEFI_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef uint64_t Status;
typedef struct { uint32_t a; uint16_t b, c; uint8_t d[8]; } Guid;
typedef struct { Guid id; void *table; } Config;
typedef struct { uint16_t scan, unicode; } Key;
typedef struct Input Input;
typedef struct Output Output;
struct Input {
    void *reset;
    Status (*read)(Input *, Key *);
};
struct Output {
    void *reset;
    Status (*print)(Output *, uint16_t *);
    void *test;
    Status (*query)(Output *, size_t, size_t *, size_t *);
    void *set_mode;
    Status (*color)(Output *, size_t);
    Status (*clear)(Output *);
    void *position, *cursor;
    struct { int32_t max, mode, attribute, column, row; uint8_t visible; } *state;
};
typedef struct {
    uint32_t version, width, height, format, r, g, b, reserved, stride;
} GraphicsInfo;
typedef struct {
    uint32_t max, current;
    GraphicsInfo *info;
    size_t info_size;
    uint64_t base;
    size_t bytes;
} GraphicsMode;
typedef struct { void *ops[3]; GraphicsMode *mode; } Graphics;

typedef struct {
    uint64_t signature;
    uint32_t revision, size, crc, reserved;
} Header;
typedef struct {
    Header hdr;
    void *slots0[4];
    Status (*get_map)(size_t *, void *, size_t *, size_t *, uint32_t *);
    void *slots5[11];
    Status (*handle_protocol)(void *, Guid *, void **);
    void *slots17[11];
    Status (*stall)(size_t);
    void *slots29[8];
    Status (*locate)(Guid *, void *, void **);
} BootServices;
typedef struct {
    Header hdr;
    uint16_t *vendor;
    uint32_t revision;
    void *in_handle;
    Input *in;
    void *out_handle;
    Output *out;
    void *err_handle, *err, *runtime;
    BootServices *boot;
    size_t count;
    Config *config;
} System;
_Static_assert(sizeof(Guid) == 16 && sizeof(Config) == 24, "configuration ABI");
_Static_assert(offsetof(System, boot) == 96 && offsetof(System, config) == 112, "system ABI");
_Static_assert(offsetof(BootServices, get_map) == 56, "GetMemoryMap ABI");
_Static_assert(offsetof(BootServices, handle_protocol) == 152, "HandleProtocol ABI");
_Static_assert(offsetof(BootServices, stall) == 248, "Stall ABI");
_Static_assert(offsetof(BootServices, locate) == 320, "LocateProtocol ABI");
_Static_assert(offsetof(Output, state) == 72 && offsetof(GraphicsMode, base) == 24, "console ABI");
#endif
