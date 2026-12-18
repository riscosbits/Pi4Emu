/*
 * Raspberry Pi 4B emulation
 *
 * Copyright (C) 2022 Ovchinnikov Vitalii <vitalii.ovchinnikov@auriga.com>
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/units.h"
#include "qemu/cutils.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "hw/arm/machines-qom.h"
#include "hw/arm/raspi_platform.h"
#include "hw/display/bcm2835_fb.h"
#include "hw/core/registerfields.h"
#include "qemu/error-report.h"
#include "system/device_tree.h"
#include "hw/core/boards.h"
#include "hw/core/loader.h"
#include "hw/arm/boot.h"
#include "qom/object.h"
#include "hw/arm/bcm2838.h"
#include <libfdt.h>

#define TYPE_RASPI4B_MACHINE MACHINE_TYPE_NAME("raspi4b")
OBJECT_DECLARE_SIMPLE_TYPE(Raspi4bMachineState, RASPI4B_MACHINE)

struct Raspi4bMachineState {
    RaspiBaseMachineState parent_obj;
    BCM2838State soc;
};

/*
 * Add second memory region if board RAM amount exceeds VC base address
 * (see https://datasheets.raspberrypi.com/bcm2711/bcm2711-peripherals.pdf
 * 1.2 Address Map)
 */
static void raspi_add_memory_node(void *fdt, hwaddr mem_base, hwaddr mem_len)
{
    uint32_t acells, scells;
    char *nodename = g_strdup_printf("/memory@%" PRIx64, mem_base);

    acells = qemu_fdt_getprop_cell(fdt, "/", "#address-cells",
                                   NULL, &error_fatal);
    scells = qemu_fdt_getprop_cell(fdt, "/", "#size-cells",
                                   NULL, &error_fatal);
    /* validated by arm_load_dtb */
    g_assert(acells && scells);

    qemu_fdt_add_subnode(fdt, nodename);
    qemu_fdt_setprop_string(fdt, nodename, "device_type", "memory");
    qemu_fdt_setprop_sized_cells(fdt, nodename, "reg",
                                        acells, mem_base,
                                        scells, mem_len);

    g_free(nodename);
}

static void raspi4_modify_dtb(const struct arm_boot_info *info, void *fdt)
{
    uint64_t ram_size;

    /*
     * Temporarily disable following devices until they are implemented.
     * GENET would point at the unimplemented-device stand-in in the
     * peripherals, but no DTB reaches this guest under -kernel, so the node
     * is moot; EtherGENET is kept out with the CMOS unplug bit or a patched
     * ROM instead (riscos-pi4/tools/patch-rom-nogenet.py).
     */
    const char *nodes_to_remove[] = {
        "brcm,bcm2711-pcie",
        "brcm,bcm2711-rng200",
        "brcm,bcm2711-thermal",
        "brcm,bcm2711-genet-v5",
    };

    for (int i = 0; i < ARRAY_SIZE(nodes_to_remove); i++) {
        const char *dev_str = nodes_to_remove[i];
        int offset;

        offset = fdt_node_offset_by_compatible(fdt, -1, dev_str);
        while (offset >= 0) {
            if (fdt_nop_node(fdt, offset) == 0) {
                warn_report("bcm2711 dtb: %s has been disabled!", dev_str);
            }
            offset = fdt_node_offset_by_compatible(fdt, offset, dev_str);
        }
    }

    ram_size = board_ram_size(info->board_id);

    if (ram_size > UPPER_RAM_BASE) {
        raspi_add_memory_node(fdt, UPPER_RAM_BASE,
                              MIN(ram_size, BCM2838_PERI_LOW_BASE)
                              - UPPER_RAM_BASE);
    }
    if (ram_size > 4 * GiB &&
        qemu_fdt_getprop_cell(fdt, "/", "#address-cells",
                              NULL, &error_fatal) >= 2) {
        /* A one-cell size field cannot express a full 4 GiB. */
        for (uint64_t base = 4 * GiB; base < ram_size; base += 2 * GiB) {
            raspi_add_memory_node(fdt, base, MIN(ram_size - base, 2 * GiB));
        }
    }
}

static void raspi4b_machine_init(MachineState *machine)
{
    Raspi4bMachineState *s = RASPI4B_MACHINE(machine);
    RaspiBaseMachineState *s_base = RASPI_BASE_MACHINE(machine);
    RaspiBaseMachineClass *mc = RASPI_BASE_MACHINE_GET_CLASS(machine);
    BCM2838State *soc = &s->soc;

    s_base->binfo.modify_dtb = raspi4_modify_dtb;
    s_base->binfo.board_id = mc->board_rev;

    object_initialize_child(OBJECT(machine), "soc", soc,
                            board_soc_type(mc->board_rev));

    raspi_base_machine_init(machine, &soc->parent_obj);
}

static void raspi4b_machine_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);
    RaspiBaseMachineClass *rmc = RASPI_BASE_MACHINE_CLASS(oc);

#if HOST_LONG_BITS == 32
    rmc->board_rev = 0xa03111; /* Revision 1.1, 1 Gb RAM */
#else
    rmc->board_rev = 0xb03115; /* Revision 1.5, 2 Gb RAM */
#endif
    raspi_machine_class_common_init(mc, rmc->board_rev);
    mc->auto_create_sdcard = true;
    mc->init = raspi4b_machine_init;
}

static const TypeInfo raspi4b_machine_type = {
    .name           = TYPE_RASPI4B_MACHINE,
    .parent         = TYPE_RASPI_BASE_MACHINE,
    .instance_size  = sizeof(Raspi4bMachineState),
    .class_init     = raspi4b_machine_class_init,
    .interfaces     = aarch64_machine_interfaces,
};

/*
 * The Pi 4 has Cortex-A72 cores only. Like virt, advertise the 4 KiB
 * VMSA minimum before machine_memory_init finalizes the page size.
 * The granule affects saved RAM, so retain raspi4b for older snapshots.
 */
static void raspi4b_4k_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->minimum_page_bits = 12;
    mc->desc = "Raspberry Pi 4B (4 KiB target pages)";
}

static const TypeInfo raspi4b_4k_machine_type = {
    .name       = MACHINE_TYPE_NAME("raspi4b-4k"),
    .parent     = TYPE_RASPI4B_MACHINE,
    .class_init = raspi4b_4k_class_init,
};

#if HOST_LONG_BITS == 64
/* A separate machine preserves the memory layout of saved 2 GiB VMs.
 * The firmware reports RAM size in the revision, not just via -m. */
static void raspi4b_4g_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);
    RaspiBaseMachineClass *rmc = RASPI_BASE_MACHINE_CLASS(oc);

    rmc->board_rev = 0xc03115;
    mc->default_ram_size = board_ram_size(rmc->board_rev);
    mc->desc = "Raspberry Pi 4B (4 GiB, 4 KiB target pages)";
}

static const TypeInfo raspi4b_4g_machine_type = {
    .name       = MACHINE_TYPE_NAME("raspi4b-4k-4g"),
    .parent     = MACHINE_TYPE_NAME("raspi4b-4k"),
    .class_init = raspi4b_4g_class_init,
};

static void raspi4b_8g_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);
    RaspiBaseMachineClass *rmc = RASPI_BASE_MACHINE_CLASS(oc);

    rmc->board_rev = 0xd03115;
    mc->default_ram_size = board_ram_size(rmc->board_rev);
    mc->desc = "Raspberry Pi 4B (8 GiB, 4 KiB target pages, high RAM)";
}

static const TypeInfo raspi4b_8g_machine_type = {
    .name       = MACHINE_TYPE_NAME("raspi4b-4k-8g"),
    .parent     = MACHINE_TYPE_NAME("raspi4b-4k"),
    .class_init = raspi4b_8g_class_init,
};
#endif

static void raspi4b_machine_register_type(void)
{
    type_register_static(&raspi4b_machine_type);
    type_register_static(&raspi4b_4k_machine_type);
#if HOST_LONG_BITS == 64
    type_register_static(&raspi4b_4g_machine_type);
    type_register_static(&raspi4b_8g_machine_type);
#endif
}

type_init(raspi4b_machine_register_type)
