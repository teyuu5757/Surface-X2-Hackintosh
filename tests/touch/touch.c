// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
// Synthetic digitizer with a different report ID and length from the Yoga Goodix.
#include "i2c-hid.h"
#include <assert.h>

int main(void)
{
    const uint8_t descriptor[] = {
        0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01,   // Digitizers / Touch Screen
        0x85, 0x07, 0x09, 0x22, 0xa1, 0x02,   // Report 7, Finger
        0x09, 0x42, 0x15, 0, 0x25, 1,         // Tip Switch
        0x75, 1, 0x95, 1, 0x81, 2,
        0x75, 7, 0x81, 3,                     // Pad to one byte
        0x05, 1, 0x09, 0x30, 0x09, 0x31,      // X, Y
        0x26, 0xff, 0x0f, 0x75, 16, 0x95, 2, 0x81, 2,
        0xc0, 0xc0
    };
    struct hid_rdesc_info info;
    assert(hid_rdesc_parse(descriptor, sizeof(descriptor) - 1, &info) == HID_RDESC_COLLECTION);
    assert(hid_rdesc_parse(descriptor, sizeof(descriptor), &info) == HID_RDESC_OK);
    assert(info.napps == 1 && info.apps[0].page == 0x0d && info.apps[0].usage == 4);
    assert(hid_rdesc_report_bytes(&info, HID_REPORT_INPUT, 7) == 6);

    // Two-byte I2C length includes its own prefix. A larger read may contain padding.
    uint8_t packet[] = {8, 0, 7, 1, 0x34, 0x02, 0x56, 0x01, 0, 0};
    struct i2c_hid_input in;
    assert(i2c_hid_classify_input(&info, packet, sizeof(packet), &in) == I2C_HID_IN_REPORT);
    assert(in.id == 7 && in.report_bytes == 6 && in.report == packet + 2);
    assert(i2c_hid_classify_input(&info, packet, 7, &in) == I2C_HID_IN_BAD_LENGTH);
    packet[0] = 7;
    assert(i2c_hid_classify_input(&info, packet, 7, &in) == I2C_HID_IN_WRONG_SIZE);
    packet[0] = 8;
    packet[2] = 1;
    assert(i2c_hid_classify_input(&info, packet, 8, &in) == I2C_HID_IN_UNKNOWN_ID);
    return 0;
}
