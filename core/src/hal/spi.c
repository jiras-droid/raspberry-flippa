/* SPI HAL - STUB.
 * Implement with spidev: open("/dev/spidev<bus>.<cs>"), SPI_IOC_WR_MODE,
 * SPI_IOC_WR_MAX_SPEED_HZ, SPI_IOC_MESSAGE(1) with struct spi_ioc_transfer.
 * Note: spi0.0 is used by most LCD HATs; put modules on spi0.1 or spi1.x. */
#include "hal_internal.h"
int hal_spi_open(unsigned bus, unsigned cs, unsigned mode, uint32_t hz, fz_handle_t *out) { (void)bus; (void)cs; (void)mode; (void)hz; (void)out; return -ENOSYS; }
int hal_spi_transfer(fz_handle_t h, const uint8_t *tx, uint8_t *rx, size_t len) { (void)h; (void)tx; (void)rx; (void)len; return -ENOSYS; }
int hal_spi_close(fz_handle_t h) { (void)h; return -ENOSYS; }
