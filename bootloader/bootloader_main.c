/*
 * WordCard bare-metal OTA bootloader.
 *
 * Runs before the SoftDevice/application after every reset. It has no BLE
 * stack: firmware upload and CRC verification are performed by the running
 * application into Bank 1. This bootloader only handles the atomic part:
 * verify Bank 1, copy it to Bank 0, verify Bank 0, record state, boot app.
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "nrf.h"
#include "wc_ota_layout.h"

#define WC_FW_VECTOR_SP_MIN       0x20000000UL
#define WC_FW_VECTOR_SP_MAX       0x20010000UL
#define WC_FW_SOFTDEVICE_BASE     0x00001000UL
#define WC_FW_MBR_IRQ_FORWARD     0x20000000UL

/* Programmed into UICR by the flash loader together with the bootloader hex. */
#if defined (__CC_ARM)
#pragma push
#pragma diag_suppress 1296
uint32_t m_uicr_bootloader_start_address
    __attribute__((at(0x10001014UL))) = WC_OTA_BOOTLOADER_ADDR;
#pragma pop
#endif

static uint32_t state_crc(const wc_ota_state_t * state)
{
    return wc_crc32_finish(
        wc_crc32_update(0xFFFFFFFFUL, (const uint8_t *)state,
                        (uint32_t)(sizeof(wc_ota_state_t) - sizeof(uint32_t))));
}

static bool state_load(wc_ota_state_t * state)
{
    memcpy(state, (const void *)WC_OTA_STATE_ADDR, sizeof(*state));

    if (state->magic != WC_OTA_STATE_MAGIC)
    {
        return false;
    }
    if (state->mode != WC_OTA_MODE_ACTIVE &&
        state->mode != WC_OTA_MODE_PENDING)
    {
        return false;
    }
    return (state->state_crc == state_crc(state));
}

static uint32_t flash_crc(uint32_t address, uint32_t size)
{
    uint32_t crc = 0xFFFFFFFFUL;

    crc = wc_crc32_update(crc, (const uint8_t *)address, size);
    return wc_crc32_finish(crc);
}

static bool image_vector_valid(uint32_t storage_addr, uint32_t size)
{
    uint32_t sp;
    uint32_t reset;
    uint32_t reset_addr;

    if ((size < WC_OTA_MIN_IMAGE_SIZE) || (size > WC_OTA_MAX_IMAGE_SIZE))
    {
        return false;
    }

    sp    = *(volatile uint32_t *)(storage_addr);
    reset = *(volatile uint32_t *)(storage_addr + 4U);

    if ((sp & 0x3UL) != 0UL ||
        (sp < WC_FW_VECTOR_SP_MIN) || (sp > WC_FW_VECTOR_SP_MAX))
    {
        return false;
    }
    if ((reset & 1UL) == 0UL)
    {
        return false;
    }

    reset_addr = reset & ~1UL;

    /* The image is linked for Bank 0; its reset vector must point into it. */
    return (reset_addr >= WC_OTA_BANK0_ADDR) &&
           (reset_addr < (WC_OTA_BANK0_ADDR + size));
}

static void flash_wait_ready(void)
{
    while (NRF_NVMC->READY == NVMC_READY_READY_Busy)
    {
    }
}

static void flash_erase_page(uint32_t address)
{
    flash_wait_ready();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een;
    __ISB();
    __DSB();
    NRF_NVMC->ERASEPAGE = address;
    __DSB();
    flash_wait_ready();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
    __ISB();
    __DSB();
}

static void flash_write_word(uint32_t address, uint32_t value)
{
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
    __ISB();
    __DSB();
    *(volatile uint32_t *)address = value;
    __DSB();
    flash_wait_ready();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
    __ISB();
    __DSB();
}

static void state_write(uint32_t mode, uint32_t size, uint32_t crc)
{
    wc_ota_state_t state;
    uint32_t i;
    const uint32_t * words = (const uint32_t *)&state;

    memset(&state, 0, sizeof(state));
    state.magic      = WC_OTA_STATE_MAGIC;
    state.seq        = 0UL;
    state.mode       = mode;
    state.image_size = size;
    state.image_crc  = crc;
    state.state_crc  = state_crc(&state);

    flash_erase_page(WC_OTA_STATE_ADDR);
    for (i = 0U; i < (sizeof(state) / sizeof(uint32_t)); i++)
    {
        flash_write_word(WC_OTA_STATE_ADDR + (i * 4UL), words[i]);
    }
}

static bool copy_bank1_to_bank0(uint32_t size)
{
    uint32_t offset;
    uint32_t pages = (size + WC_OTA_PAGE_SIZE - 1UL) / WC_OTA_PAGE_SIZE;
    uint32_t page;

    if (pages > (WC_OTA_BANK0_SIZE / WC_OTA_PAGE_SIZE))
    {
        return false;
    }

    for (page = 0U; page < pages; page++)
    {
        uint32_t page_base = page * WC_OTA_PAGE_SIZE;
        uint32_t page_end  = page_base + WC_OTA_PAGE_SIZE;

        if (page_end > size)
        {
            page_end = size;
        }

        flash_erase_page(WC_OTA_BANK0_ADDR + page_base);

        for (offset = page_base; offset < page_end; offset += 4UL)
        {
            uint32_t value = *(volatile uint32_t *)(WC_OTA_BANK1_ADDR + offset);

            flash_write_word(WC_OTA_BANK0_ADDR + offset, value);
        }
    }

    return true;
}

static void boot_application(void)
{
    uint32_t sp;
    uint32_t reset;
    void (*entry)(void);

    NVIC->ICER[0] = 0xFFFFFFFFUL;
    NVIC->ICPR[0] = 0xFFFFFFFFUL;

    *(volatile uint32_t *)WC_FW_MBR_IRQ_FORWARD = WC_FW_SOFTDEVICE_BASE;
    __DSB();
    __ISB();

    __set_CONTROL(0x00000000UL);
    __set_PRIMASK(0x00000000UL);
    __set_BASEPRI(0x00000000UL);
    __set_FAULTMASK(0x00000000UL);

    /* Jump to the SoftDevice reset handler; the SoftDevice then starts the app. */
    sp    = *(volatile uint32_t *)(WC_FW_SOFTDEVICE_BASE);
    reset = *(volatile uint32_t *)(WC_FW_SOFTDEVICE_BASE + 4U);

    __set_MSP(sp);
    entry = (void (*)(void))reset;
    entry();

    for (;;)
    {
    }
}

static void boot_fail_halt(void)
{
    for (;;)
    {
        __WFI();
    }
}

int main(void)
{
    wc_ota_state_t state;
    bool have_state;
    bool boot_ok = false;

    have_state = state_load(&state);

    if (have_state && (state.mode == WC_OTA_MODE_PENDING))
    {
        uint32_t size = state.image_size;
        uint32_t crc  = state.image_crc;

        if (image_vector_valid(WC_OTA_BANK1_ADDR, size) &&
            (flash_crc(WC_OTA_BANK1_ADDR, size) == crc))
        {
            if (copy_bank1_to_bank0(size) &&
                image_vector_valid(WC_OTA_BANK0_ADDR, size) &&
                (flash_crc(WC_OTA_BANK0_ADDR, size) == crc))
            {
                state_write(WC_OTA_MODE_ACTIVE, size, crc);
                state.mode       = WC_OTA_MODE_ACTIVE;
                state.image_size = size;
                state.image_crc  = crc;
                have_state       = true;
                boot_ok          = true;
            }
        }
    }

    if (!boot_ok)
    {
        if (have_state && (state.mode == WC_OTA_MODE_ACTIVE) &&
            image_vector_valid(WC_OTA_BANK0_ADDR, state.image_size) &&
            (flash_crc(WC_OTA_BANK0_ADDR, state.image_size) == state.image_crc))
        {
            boot_ok = true;
        }
        else if (image_vector_valid(WC_OTA_BANK0_ADDR, WC_OTA_BANK0_SIZE))
        {
            /* First boot after flashing via J-Link (state page erased) or a
             * pending image that failed validation: boot Bank 0 if it has a
             * plausible application vector table. */
            boot_ok = true;
        }
    }

    if (!boot_ok)
    {
        boot_fail_halt();
    }

    boot_application();
    return 0;
}
