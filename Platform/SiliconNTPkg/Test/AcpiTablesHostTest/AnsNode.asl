// The node of the disk controller the M4 MacBook Pro must get (SiliconNT
// docs/findings/0086), written from the tree of run R46 by other means than the
// firmware's code. One line for each thing in it.
    Device (ANS0)
    {
        Name (_HID, "SLNT0001")
        Name (_UID, 0)
        Name (_CCA, 0)
        Name (_CRS, ResourceTemplate ()
        {
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x481600000, 0x481687FFF, 0x0, 0x88000)   // memory ans-0
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x481050000, 0x481053FFF, 0x0, 0x4000)   // memory ans-1
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485CC0000, 0x485D1FFFF, 0x0, 0x60000)   // memory ans-3
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x483000000, 0x483FFFFFF, 0x0, 0x1000000)   // memory ans-4
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485B90000, 0x485B9BFFF, 0x0, 0xC000)   // memory ans-5
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485D47C00, 0x485D4BBFF, 0x0, 0x4000)   // memory ans-6
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485D60000, 0x485D67FFF, 0x0, 0x8000)   // memory ans-7
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485D70000, 0x485D77FFF, 0x0, 0x8000)   // memory ans-8
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x4C5CC0000, 0x4C5D1FFFF, 0x0, 0x60000)   // memory ans-nvme
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485C00000, 0x485C03FFF, 0x0, 0x4000)   // memory ans-10
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485C20000, 0x485C23FFF, 0x0, 0x4000)   // memory ans-11
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485B00000, 0x485B2FFFF, 0x0, 0x30000)   // memory ans-12
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485C50000, 0x485C5BFFF, 0x0, 0xC000)   // memory sart-ans-0
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x485D44000, 0x485D47BFF, 0x0, 0x3C00)   // memory sart-ans-1
            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x380700538, 0x38070053B, 0x0, 0x4)   // memory ans-pmgr
            Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 255 }   // line ans-0
            Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 254 }   // line ans-1
            Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 257 }   // line ans-2
            Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 256 }   // line ans-3
            Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 258 }   // line ans-4
        })
        Name (_DSD, Package ()
        {
            ToUUID ("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
            Package ()
            {
                Package (2) { "memory-names", Package () { "ans-0", "ans-1", "ans-3", "ans-4", "ans-5", "ans-6", "ans-7", "ans-8", "ans-nvme", "ans-10", "ans-11", "ans-12", "sart-ans-0", "sart-ans-1", "ans-pmgr" } },
                Package (2) { "interrupt-names", Package () { "ans-0", "ans-1", "ans-2", "ans-3", "ans-4" } },
                Package (2) { "nvme-secure-bar", 1 },
                Package (2) { "sart-version", 3 },
                Package (2) { "ans/nvme-interrupt-idx", 4 },
                Package (2) { "ans/iop-version", 1 },
                Package (2) { "ans/clock-gates", 1 },
                Package (2) { "ans/nvme-queue-entries", 0x40 },
                Package (2) { "ans/nvme-linear-sq", 1 },
                Package (2) { "ans/iommu-parent", 0x10A },
                Package (2) { "ans/nand-debug", Package () { 1, 0 } },
                Package (2) { "ans/namespaces", Package () { 1, 1, 0, 2, 8, 0x300, 3, 0xD, 0x8000 } },
                Package (2) { "ans/compatible", "iop,ascwrap-v6" },
                Package (2) { "ans/msp-bfh-params", Package () { 0x10001, 0xDEADBEEF, 2, 0x68, 0xFFFFFFFF, 0x2A0001, 0x8C00, 0x8E087802, 0x368819, 0x6B398E7C, 0x9048000D, 0, 0x9054, 0x90500000, 0xF000, 0xF000905C, 0x20000, 0x8900018, 0x402000, 0x106108A8, 0x8900400, 0x1402000, 0x106108A8, 0x30400, 0x614D0010, 0x6F6F4263, 0x6736316B, 0x4D5F345F, 0x4424C, 0x10004, 0 } },
                Package (2) { "ans/nvme-num-sl", 3 },
                Package (2) { "ans/clock-ids", Package () { 0x15F, 0x15E, 0x160 } },
                Package (2) { "ans/ignore-gating", 1 },
                Package (2) { "ans/tunable-table-bundle", "pgibdglt" },
                Package (2) { "ans/power-gates", 1 },
                Package (2) { "ans/afc-aiu-ans-dual-tunables", 1 },
                Package (2) { "ans/command-accelerator-tunables", 1 },
                Package (2) { "ans/storage-lane-common-tunables", 1 },
                Package (2) { "ans/ccu-security-interrupt-tunables", 1 },
                Package (2) { "iop-ans-nub/shutdown-sleep", 1 },
                Package (2) { "iop-ans-nub/quiesced", 1 },
                Package (2) { "iop-ans-nub/compatible", "iop-nub,rtbuddy-v2" },
                Package (2) { "iop-ans-nub/power-managed", 1 },
                Package (2) { "iop-ans-nub/continuous-time", 1 },
                Package (2) { "iop-ans-nub/cold-boot-after-hibernate", 1 },
                Package (2) { "iop-ans-nub/no-hibernate-sleep", 1 },
                Package (2) { "iop-ans-nub/crashlog-non-fatal", 1 },
                Package (2) { "iop-ans-nub/pre-loaded", 1 },
                Package (2) { "iop-ans-nub/running", 1 },
                Package (2) { "sart-ans/power-canary-offset", 0 },
                Package (2) { "sart-ans/sart-power-managed", 1 },
                Package (2) { "sart-ans/compatible", "sart,coastguard" },
                Package (2) { "sart-ans/sart-power-reg-offset", 0x13E8 },
            }
        })
    }
