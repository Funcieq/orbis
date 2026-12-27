#ifndef ORBIS_PCI_H
#define ORBIS_PCI_H

#include <stdint.h>

typedef struct PciDevice {
    uint8_t bus;
    uint8_t slot;
    uint8_t func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t prog_if;
} PciDevice;

void orbis_pci_init(void);
uint64_t orbis_pci_count(void);
uint64_t orbis_pci_bus(uint64_t idx);
uint64_t orbis_pci_slot(uint64_t idx);
uint64_t orbis_pci_func(uint64_t idx);
uint64_t orbis_pci_vendor(uint64_t idx);
uint64_t orbis_pci_device(uint64_t idx);
uint64_t orbis_pci_class_code(uint64_t idx);
const char *orbis_pci_class_name(uint64_t idx);

#endif /* ORBIS_PCI_H */
