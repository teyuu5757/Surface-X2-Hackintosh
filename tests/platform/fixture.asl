// SPDX-License-Identifier: BSD-2-Clause-Patent
// Synthetic resources for QEMU loader tests only. No DSDT or vendor AML.
DefinitionBlock ("", "SSDT", 2, "TEST", "SAMTEST", 1)
{
    Scope (\_SB)
    {
        Device (UR23)
        {
            Name (_HID, "TEST0023")
            Name (_CRS, ResourceTemplate () {
                Memory32Fixed (ReadWrite, 0x00898000, 0x4000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) {493}
            })
        }
        Device (SSH)
        {
            Name (_HID, "MSHW0084")
            Name (_CRS, ResourceTemplate () {
                UartSerialBusV2 (4000000, DataBitsEight, StopBitsOne, 0,
                    LittleEndian, ParityTypeNone, FlowControlNone, 32, 32,
                    "\\_SB.UR23", 0, ResourceConsumer, , Exclusive)
            })
        }
    }
}
