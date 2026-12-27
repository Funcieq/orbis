#ifndef ORBIS_ATA_H
#define ORBIS_ATA_H

#include <stdint.h>

void orbis_ata_init(void);
int orbis_ata_present(void);
uint64_t orbis_ata_sector_count(void);
int orbis_ata_read_sector(uint32_t lba, uint8_t *buf);
int orbis_ata_write_sector(uint32_t lba, const uint8_t *buf);

#endif /* ORBIS_ATA_H */
