#include "wc_flash.h"

#include <string.h>

#include "app_error.h"
#include "nrf_delay.h"
#include "nrf_gpio.h"
#include "nrf_log.h"
#include "nrfx_spim.h"

#define WC_FLASH_SCK_PIN        3
#define WC_FLASH_MOSI_PIN       2
#define WC_FLASH_MISO_PIN       28
#define WC_FLASH_CS_PIN         29
#define WC_SD_CS_PIN            12

#define WC_FLASH_SPIM_INSTANCE  0
#define WC_FLASH_SPI_FREQ       NRF_SPIM_FREQ_8M
#define WC_FLASH_PAGE_SIZE      256U
#define WC_FLASH_SECTOR_SIZE    4096U
#define WC_FLASH_READ_CHUNK     64U
#define WC_FLASH_TX_CHUNK       128U

#define WC_FLASH_CMD_WRITE_ENABLE   0x06U
#define WC_FLASH_CMD_READ_STATUS    0x05U
#define WC_FLASH_CMD_READ_DATA      0x03U
#define WC_FLASH_CMD_PAGE_PROGRAM   0x02U
#define WC_FLASH_CMD_SECTOR_ERASE   0x20U
#define WC_FLASH_CMD_JEDEC_ID       0x9FU

static nrfx_spim_t m_spim = NRFX_SPIM_INSTANCE(WC_FLASH_SPIM_INSTANCE);
static uint8_t m_dummy[WC_FLASH_READ_CHUNK];
static uint32_t m_jedec_id;
static uint32_t m_size_bytes;
static bool m_present;


static void cs_low(void)
{
    nrf_gpio_pin_clear(WC_FLASH_CS_PIN);
}


static void cs_high(void)
{
    nrf_gpio_pin_set(WC_FLASH_CS_PIN);
}


static bool spi_tx(const uint8_t * data, uint32_t length)
{
    nrfx_spim_xfer_desc_t desc = NRFX_SPIM_XFER_TX(data, length);

    return (nrfx_spim_xfer(&m_spim, &desc, 0) == NRFX_SUCCESS);
}


static bool spi_rx(uint8_t * data, uint32_t length)
{
    uint32_t remaining = length;

    while (remaining > 0U)
    {
        uint32_t chunk = (remaining > WC_FLASH_READ_CHUNK) ? WC_FLASH_READ_CHUNK : remaining;
        nrfx_spim_xfer_desc_t desc = NRFX_SPIM_XFER_TRX(m_dummy, chunk, data, chunk);

        if (nrfx_spim_xfer(&m_spim, &desc, 0) != NRFX_SUCCESS)
        {
            return false;
        }

        data += chunk;
        remaining -= chunk;
    }

    return true;
}


bool wc_flash_wait_ready(uint32_t timeout_ms)
{
    uint8_t status = 0xFFU;

    do
    {
        cs_low();

        uint8_t cmd = WC_FLASH_CMD_READ_STATUS;

        if (!spi_tx(&cmd, 1U) || !spi_rx(&status, 1U))
        {
            cs_high();
            return false;
        }

        cs_high();

        if ((status & 0x01U) == 0U)
        {
            return true;
        }

        if (timeout_ms == 0U)
        {
            return false;
        }

        nrf_delay_ms(1);
        timeout_ms--;
    } while (true);
}


static bool write_enable(void)
{
    uint8_t cmd = WC_FLASH_CMD_WRITE_ENABLE;

    cs_low();
    bool ok = spi_tx(&cmd, 1U);
    cs_high();

    return ok;
}


static bool page_program(uint32_t address, const uint8_t * data, uint32_t length)
{
    uint8_t header[4] =
    {
        WC_FLASH_CMD_PAGE_PROGRAM,
        (uint8_t)(address >> 16),
        (uint8_t)(address >> 8),
        (uint8_t)address,
    };

    if (!write_enable())
    {
        return false;
    }

    cs_low();
    bool ok = spi_tx(header, sizeof(header));

    while (ok && (length > 0U))
    {
        uint32_t chunk = (length > WC_FLASH_TX_CHUNK) ? WC_FLASH_TX_CHUNK : length;

        ok = spi_tx(data, chunk);
        data += chunk;
        length -= chunk;
    }

    cs_high();

    if (!ok)
    {
        return false;
    }

    return wc_flash_wait_ready(100);
}


bool wc_flash_read(uint32_t address, void * buffer, uint32_t length)
{
    if (!m_present || (buffer == NULL) || (length == 0U))
    {
        return false;
    }

    uint8_t header[4] =
    {
        WC_FLASH_CMD_READ_DATA,
        (uint8_t)(address >> 16),
        (uint8_t)(address >> 8),
        (uint8_t)address,
    };

    cs_low();
    bool ok = spi_tx(header, sizeof(header)) && spi_rx((uint8_t *)buffer, length);
    cs_high();

    return ok;
}


bool wc_flash_write(uint32_t address, const void * buffer, uint32_t length)
{
    if (!m_present || (buffer == NULL) || (length == 0U))
    {
        return false;
    }

    const uint8_t * src = (const uint8_t *)buffer;

    while (length > 0U)
    {
        uint32_t page_space = WC_FLASH_PAGE_SIZE - (address % WC_FLASH_PAGE_SIZE);
        uint32_t chunk = (length > page_space) ? page_space : length;

        if (!page_program(address, src, chunk))
        {
            return false;
        }

        address += chunk;
        src += chunk;
        length -= chunk;
    }

    return true;
}


bool wc_flash_erase_sector(uint32_t address)
{
    if (!m_present)
    {
        return false;
    }

    uint8_t header[4] =
    {
        WC_FLASH_CMD_SECTOR_ERASE,
        (uint8_t)(address >> 16),
        (uint8_t)(address >> 8),
        (uint8_t)address,
    };

    if (!write_enable())
    {
        return false;
    }

    cs_low();
    bool ok = spi_tx(header, sizeof(header));
    cs_high();

    if (!ok)
    {
        return false;
    }

    return wc_flash_wait_ready(1000);
}


void wc_flash_init(void)
{
    m_present = false;
    m_jedec_id = 0;
    m_size_bytes = 0;

    memset(m_dummy, 0xFF, sizeof(m_dummy));

    /* Deselect the SD card before touching the shared SPI bus. */
    nrf_gpio_cfg_output(WC_SD_CS_PIN);
    nrf_gpio_pin_set(WC_SD_CS_PIN);

    nrf_gpio_cfg_output(WC_FLASH_CS_PIN);
    nrf_gpio_pin_set(WC_FLASH_CS_PIN);

    nrfx_spim_config_t config = NRFX_SPIM_DEFAULT_CONFIG;
    config.sck_pin        = WC_FLASH_SCK_PIN;
    config.mosi_pin       = WC_FLASH_MOSI_PIN;
    config.miso_pin       = WC_FLASH_MISO_PIN;
    config.ss_pin         = NRFX_SPIM_PIN_NOT_USED;
    config.frequency      = WC_FLASH_SPI_FREQ;
    config.mode           = NRF_SPIM_MODE_0;
    config.bit_order      = NRF_SPIM_BIT_ORDER_MSB_FIRST;

    APP_ERROR_CHECK(nrfx_spim_init(&m_spim, &config, NULL, NULL));

    uint8_t cmd = WC_FLASH_CMD_JEDEC_ID;
    uint8_t id[3] = { 0, 0, 0 };

    cs_low();
    bool ok = spi_tx(&cmd, 1U) && spi_rx(id, sizeof(id));
    cs_high();

    if (!ok)
    {
        NRF_LOG_ERROR("FLASH: JEDEC read failed.");
        return;
    }

    m_jedec_id = ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2];

    if (id[0] != 0xEFU)
    {
        NRF_LOG_ERROR("FLASH: no Winbond flash, JEDEC 0x%06X.", (unsigned)m_jedec_id);
        return;
    }

    /* Winbond capacity code: 0x14 = 1 MB, 0x15 = 2 MB, etc. */
    if ((id[2] < 0x14U) || (id[2] > 0x1FU))
    {
        NRF_LOG_ERROR("FLASH: unsupported capacity code 0x%02X.", (unsigned)id[2]);
        return;
    }

    m_size_bytes = 1UL << id[2];
    m_present = true;

    NRF_LOG_INFO("FLASH: JEDEC 0x%06X, %u KB, %u blocks.",
                 (unsigned)m_jedec_id,
                 (unsigned)(m_size_bytes / 1024U),
                 (unsigned)(m_size_bytes / WC_FLASH_SECTOR_SIZE));
}


bool wc_flash_is_present(void)
{
    return m_present;
}


uint32_t wc_flash_size_bytes(void)
{
    return m_size_bytes;
}


uint32_t wc_flash_block_count(void)
{
    return m_size_bytes / WC_FLASH_SECTOR_SIZE;
}


uint32_t wc_flash_jedec_id(void)
{
    return m_jedec_id;
}
