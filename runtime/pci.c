#include "pci.h"

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC
#define PCI_MAX_DEVICES 64

static inline void pci_outl(uint16_t port, uint32_t val) {
    __asm__ volatile ("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint32_t pci_inl(uint16_t port) {
    uint32_t ret;
    __asm__ volatile ("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static PciDevice devices[PCI_MAX_DEVICES];
static uint64_t device_count = 0;

static uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t addr = (1u << 31) |
                    ((uint32_t)bus << 16) |
                    ((uint32_t)slot << 11) |
                    ((uint32_t)func << 8) |
                    ((uint32_t)offset & 0xFCu);
    pci_outl(PCI_CONFIG_ADDR, addr);
    return pci_inl(PCI_CONFIG_DATA);
}

static void record_function(uint8_t bus, uint8_t slot, uint8_t func) {
    if (device_count >= PCI_MAX_DEVICES) {
        return;
    }
    uint32_t id = pci_read32(bus, slot, func, 0x00);
    uint16_t vendor = (uint16_t)(id & 0xFFFFu);
    if (vendor == 0xFFFFu) {
        return;
    }
    uint16_t device = (uint16_t)((id >> 16) & 0xFFFFu);
    uint32_t cls = pci_read32(bus, slot, func, 0x08);

    PciDevice *d = &devices[device_count++];
    d->bus = bus;
    d->slot = slot;
    d->func = func;
    d->vendor_id = vendor;
    d->device_id = device;
    d->prog_if = (uint8_t)((cls >> 8) & 0xFFu);
    d->subclass = (uint8_t)((cls >> 16) & 0xFFu);
    d->class_code = (uint8_t)((cls >> 24) & 0xFFu);
}

void orbis_pci_init(void) {
    device_count = 0;
    for (uint16_t slot = 0; slot < 32; slot++) {
        uint32_t id = pci_read32(0, (uint8_t)slot, 0, 0x00);
        if ((id & 0xFFFFu) == 0xFFFFu) {
            continue;
        }
        record_function(0, (uint8_t)slot, 0);
        uint32_t hdr = pci_read32(0, (uint8_t)slot, 0, 0x0C);
        uint8_t hdr_type = (uint8_t)((hdr >> 16) & 0xFFu);
        if (hdr_type & 0x80u) {
            for (uint8_t func = 1; func < 8; func++) {
                record_function(0, (uint8_t)slot, func);
            }
        }
    }
}

uint64_t orbis_pci_count(void) {
    return device_count;
}

uint64_t orbis_pci_bus(uint64_t idx) {
    return (idx < device_count) ? devices[idx].bus : 0;
}

uint64_t orbis_pci_slot(uint64_t idx) {
    return (idx < device_count) ? devices[idx].slot : 0;
}

uint64_t orbis_pci_func(uint64_t idx) {
    return (idx < device_count) ? devices[idx].func : 0;
}

uint64_t orbis_pci_vendor(uint64_t idx) {
    return (idx < device_count) ? devices[idx].vendor_id : 0;
}

uint64_t orbis_pci_device(uint64_t idx) {
    return (idx < device_count) ? devices[idx].device_id : 0;
}

uint64_t orbis_pci_class_code(uint64_t idx) {
    return (idx < device_count) ? devices[idx].class_code : 0;
}

const char *orbis_pci_class_name(uint64_t idx) {
    if (idx >= device_count) {
        return "Unknown";
    }
    switch (devices[idx].class_code) {
    case 0x01: return "Mass Storage";
    case 0x02: return "Network";
    case 0x03: return "Display";
    case 0x04: return "Multimedia";
    case 0x05: return "Memory";
    case 0x06: return "Bridge";
    case 0x07: return "Communication";
    case 0x08: return "System Peripheral";
    case 0x0C: return "Serial Bus (USB/SMBus)";
    default:   return "Other";
    }
}
