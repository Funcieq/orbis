#include "ata.h"

#define ATA_IO_BASE   0x1F0
#define ATA_CTRL_BASE 0x3F6

#define ATA_REG_DATA   (ATA_IO_BASE + 0)
#define ATA_REG_ERROR  (ATA_IO_BASE + 1)
#define ATA_REG_SECCNT (ATA_IO_BASE + 2)
#define ATA_REG_LBA0   (ATA_IO_BASE + 3)
#define ATA_REG_LBA1   (ATA_IO_BASE + 4)
#define ATA_REG_LBA2   (ATA_IO_BASE + 5)
#define ATA_REG_DRIVE  (ATA_IO_BASE + 6)
#define ATA_REG_STATUS (ATA_IO_BASE + 7)
#define ATA_REG_CMD    (ATA_IO_BASE + 7)

#define ATA_STATUS_ERR 0x01
#define ATA_STATUS_DRQ 0x08
#define ATA_STATUS_DF  0x20
#define ATA_STATUS_BSY 0x80

#define ATA_CMD_READ_PIO  0x20
#define ATA_CMD_WRITE_PIO 0x30
#define ATA_CMD_FLUSH     0xE7
#define ATA_CMD_IDENTIFY  0xEC

static int ata_found = 0;
static uint64_t ata_sectors = 0;

static inline void ata_outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t ata_inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline void ata_outw(uint16_t port, uint16_t val) {
    __asm__ volatile ("outw %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint16_t ata_inw(uint16_t port) {
    uint16_t ret;
    __asm__ volatile ("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static void ata_400ns_delay(void) {
    for (int i = 0; i < 4; i++) {
        (void)ata_inb(ATA_CTRL_BASE);
    }
}

static int ata_wait_not_busy(void) {
    for (int i = 0; i < 100000; i++) {
        uint8_t st = ata_inb(ATA_REG_STATUS);
        if (st == 0 || st == 0xFF) {
            return 0;
        }
        if (!(st & ATA_STATUS_BSY)) {
            return 1;
        }
    }
    return 0;
}

static int ata_wait_drq(void) {
    for (int i = 0; i < 100000; i++) {
        uint8_t st = ata_inb(ATA_REG_STATUS);
        if (st & (ATA_STATUS_ERR | ATA_STATUS_DF)) {
            return 0;
        }
        if (!(st & ATA_STATUS_BSY) && (st & ATA_STATUS_DRQ)) {
            return 1;
        }
    }
    return 0;
}

void orbis_ata_init(void) {
    ata_found = 0;
    ata_sectors = 0;

    uint8_t status = ata_inb(ATA_REG_STATUS);
    if (status == 0xFF) {
        return; /* Floating bus: no primary ATA controller */
    }

    ata_outb(ATA_REG_DRIVE, 0xA0); /* Select primary master */
    ata_400ns_delay();
    ata_outb(ATA_REG_SECCNT, 0);
    ata_outb(ATA_REG_LBA0, 0);
    ata_outb(ATA_REG_LBA1, 0);
    ata_outb(ATA_REG_LBA2, 0);
    ata_outb(ATA_REG_CMD, ATA_CMD_IDENTIFY);
    ata_400ns_delay();

    status = ata_inb(ATA_REG_STATUS);
    if (status == 0) {
        return; /* No drive attached */
    }
    if (!ata_wait_not_busy()) {
        return;
    }
    /* Ignore ATAPI/SATA non-PIO signatures */
    if (ata_inb(ATA_REG_LBA1) != 0 || ata_inb(ATA_REG_LBA2) != 0) {
        return;
    }
    if (!ata_wait_drq()) {
        return;
    }

    uint16_t id[256];
    for (int i = 0; i < 256; i++) {
        id[i] = ata_inw(ATA_REG_DATA);
    }

    ata_sectors = (uint64_t)id[60] | ((uint64_t)id[61] << 16);
    ata_found = (ata_sectors > 0);
}

int orbis_ata_present(void) {
    return ata_found;
}

uint64_t orbis_ata_sector_count(void) {
    return ata_sectors;
}

int orbis_ata_read_sector(uint32_t lba, uint8_t *buf) {
    if (!ata_found || !buf || lba >= ata_sectors) {
        return 0;
    }
    if (!ata_wait_not_busy()) {
        return 0;
    }
    ata_outb(ATA_REG_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_outb(ATA_REG_SECCNT, 1);
    ata_outb(ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
    ata_outb(ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    ata_outb(ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    ata_outb(ATA_REG_CMD, ATA_CMD_READ_PIO);
    ata_400ns_delay();

    if (!ata_wait_drq()) {
        return 0;
    }
    uint16_t *wbuf = (uint16_t *)buf;
    for (int i = 0; i < 256; i++) {
        wbuf[i] = ata_inw(ATA_REG_DATA);
    }
    return 1;
}

int orbis_ata_write_sector(uint32_t lba, const uint8_t *buf) {
    if (!ata_found || !buf || lba >= ata_sectors) {
        return 0;
    }
    if (!ata_wait_not_busy()) {
        return 0;
    }
    ata_outb(ATA_REG_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_outb(ATA_REG_SECCNT, 1);
    ata_outb(ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
    ata_outb(ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    ata_outb(ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    ata_outb(ATA_REG_CMD, ATA_CMD_WRITE_PIO);
    ata_400ns_delay();

    if (!ata_wait_drq()) {
        return 0;
    }
    const uint16_t *wbuf = (const uint16_t *)buf;
    for (int i = 0; i < 256; i++) {
        ata_outw(ATA_REG_DATA, wbuf[i]);
    }
    ata_outb(ATA_REG_CMD, ATA_CMD_FLUSH);
    return ata_wait_not_busy();
}
