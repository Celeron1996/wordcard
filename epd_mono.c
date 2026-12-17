#include "epd_mono.h"

#if EPD_MONO_ENABLE

#include <stddef.h>
#include <string.h>

#include "nrf.h"
#include "nrf_gpio.h"
#include "nrf_delay.h"
#include "nrfx_spim.h"
#include "app_error.h"
#include "nrf_log.h"

#define EPD_MONO_SPIM_INSTANCE      1
#define EPD_MONO_SCK_PIN            26
#define EPD_MONO_MOSI_PIN           27
#define EPD_MONO_CS_PIN             25
#define EPD_MONO_DC_PIN             24
#define EPD_MONO_RST_PIN            23
#define EPD_MONO_BUSY_PIN           22

#define EPD_MONO_SPI_FREQUENCY      NRF_SPIM_FREQ_2M
#define EPD_MONO_SPI_MODE           NRF_SPIM_MODE_0
#define EPD_MONO_SPI_BIT_ORDER      NRF_SPIM_BIT_ORDER_MSB_FIRST
#define EPD_MONO_SPI_CHUNK_BYTES    240
#define EPD_MONO_BUSY_TIMEOUT_MS    30000

static nrfx_spim_t m_spim = NRFX_SPIM_INSTANCE(EPD_MONO_SPIM_INSTANCE);
static uint8_t m_fb[EPD_MONO_FRAME_BYTES];
static uint8_t m_fill[64];


static bool epd_mono_wait_busy(uint32_t timeout_ms)
{
    /* SSD1680 BUSY is high while the controller is working. */
    while (nrf_gpio_pin_read(EPD_MONO_BUSY_PIN) != 0)
    {
        if (timeout_ms == 0)
        {
            return false;
        }

        nrf_delay_ms(1);
        timeout_ms--;
    }

    return true;
}


static void epd_mono_write_cmd(uint8_t cmd)
{
    nrf_gpio_pin_clear(EPD_MONO_DC_PIN);

    nrfx_spim_xfer_desc_t desc = NRFX_SPIM_XFER_TX(&cmd, 1);
    APP_ERROR_CHECK(nrfx_spim_xfer(&m_spim, &desc, 0));
}


static void epd_mono_write_data(const uint8_t * p_data, size_t length)
{
    nrf_gpio_pin_set(EPD_MONO_DC_PIN);

    while (length > 0)
    {
        uint16_t chunk = (length > EPD_MONO_SPI_CHUNK_BYTES) ? EPD_MONO_SPI_CHUNK_BYTES : (uint16_t)length;
        nrfx_spim_xfer_desc_t desc = NRFX_SPIM_XFER_TX(p_data, chunk);

        APP_ERROR_CHECK(nrfx_spim_xfer(&m_spim, &desc, 0));

        p_data += chunk;
        length -= chunk;
    }
}


static void epd_mono_write_data_byte(uint8_t data)
{
    epd_mono_write_data(&data, 1);
}


static void epd_mono_write_fill(uint8_t value, size_t length)
{
    memset(m_fill, value, sizeof(m_fill));

    while (length > 0)
    {
        size_t chunk = (length > sizeof(m_fill)) ? sizeof(m_fill) : length;
        epd_mono_write_data(m_fill, chunk);
        length -= chunk;
    }
}


static void epd_mono_hw_reset(void)
{
    nrf_delay_ms(100);
    nrf_gpio_pin_clear(EPD_MONO_RST_PIN);
    nrf_delay_ms(10);
    nrf_gpio_pin_set(EPD_MONO_RST_PIN);
    nrf_delay_ms(10);

    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD reset busy timeout.");
    }
}


static void epd_mono_write_frame(void)
{
    epd_mono_write_cmd(0x24);
    epd_mono_write_data(m_fb, sizeof(m_fb));
}


static void epd_mono_write_old_frame(void)
{
    epd_mono_write_cmd(0x26);
    epd_mono_write_data(m_fb, sizeof(m_fb));
}


static void epd_mono_update_full(void)
{
    epd_mono_write_cmd(0x22);
    epd_mono_write_data_byte(0xF4);
    epd_mono_write_cmd(0x20);

    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD full update busy timeout.");
    }
}


static void epd_mono_update_fast(void)
{
    epd_mono_write_cmd(0x22);
    epd_mono_write_data_byte(0xC7);
    epd_mono_write_cmd(0x20);

    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD fast update busy timeout.");
    }
}


static void epd_mono_update_partial(void)
{
    epd_mono_write_cmd(0x22);
    epd_mono_write_data_byte(0xDC);
    epd_mono_write_cmd(0x20);

    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD partial update busy timeout.");
    }
}


static void epd_mono_fast_mode1_init(void)
{
    epd_mono_hw_reset();

    epd_mono_write_cmd(0x12); /* SW reset */
    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD SW reset busy timeout.");
    }

    epd_mono_write_cmd(0x18);
    epd_mono_write_data_byte(0x80);

    epd_mono_write_cmd(0x22);
    epd_mono_write_data_byte(0xB1);
    epd_mono_write_cmd(0x20);
    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD mode1 step1 busy timeout.");
    }

    epd_mono_write_cmd(0x1A);
    epd_mono_write_data_byte(0x64);
    epd_mono_write_data_byte(0x00);

    epd_mono_write_cmd(0x22);
    epd_mono_write_data_byte(0x91);
    epd_mono_write_cmd(0x20);
    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD mode1 step2 busy timeout.");
    }
}


static void epd_mono_fast_mode2_init(void)
{
    epd_mono_hw_reset();

    epd_mono_write_cmd(0x12);
    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD SW reset busy timeout.");
    }

    epd_mono_write_cmd(0x18);
    epd_mono_write_data_byte(0x80);

    epd_mono_write_cmd(0x22);
    epd_mono_write_data_byte(0xB1);
    epd_mono_write_cmd(0x20);
    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD mode2 step1 busy timeout.");
    }

    epd_mono_write_cmd(0x1A);
    epd_mono_write_data_byte(0x5A);
    epd_mono_write_data_byte(0x00);

    epd_mono_write_cmd(0x22);
    epd_mono_write_data_byte(0x91);
    epd_mono_write_cmd(0x20);
    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD mode2 step2 busy timeout.");
    }
}


static void epd_mono_display_clear(void)
{
    epd_mono_write_cmd(0x3C);
    epd_mono_write_data_byte(0x05);

    epd_mono_write_cmd(0x24);
    epd_mono_write_fill(0xFF, EPD_MONO_FRAME_BYTES);
    (void)epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS);

    epd_mono_write_cmd(0x26);
    epd_mono_write_fill(0x00, EPD_MONO_FRAME_BYTES);
}


static void epd_mono_clear_r26h(void)
{
    epd_mono_write_cmd(0x26);
    epd_mono_write_fill(0xFF, EPD_MONO_FRAME_BYTES);
}


void epd_mono_init(void)
{
    nrf_gpio_cfg_output(EPD_MONO_DC_PIN);
    nrf_gpio_cfg_output(EPD_MONO_RST_PIN);
    nrf_gpio_pin_set(EPD_MONO_DC_PIN);
    nrf_gpio_pin_set(EPD_MONO_RST_PIN);

    /* SSD1680 BUSY is high while busy; pull-down gives a defined idle when absent. */
    nrf_gpio_cfg_input(EPD_MONO_BUSY_PIN, NRF_GPIO_PIN_PULLDOWN);

    nrfx_spim_config_t config = NRFX_SPIM_DEFAULT_CONFIG;
    config.sck_pin        = EPD_MONO_SCK_PIN;
    config.mosi_pin       = EPD_MONO_MOSI_PIN;
    config.miso_pin       = NRFX_SPIM_PIN_NOT_USED;
    config.ss_pin         = EPD_MONO_CS_PIN;
    config.ss_active_high = false;
    config.frequency      = EPD_MONO_SPI_FREQUENCY;
    config.mode           = EPD_MONO_SPI_MODE;
    config.bit_order      = EPD_MONO_SPI_BIT_ORDER;

    APP_ERROR_CHECK(nrfx_spim_init(&m_spim, &config, NULL, NULL));

    epd_mono_hw_reset();

    epd_mono_write_cmd(0x12); /* SW reset */
    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD init busy timeout.");
    }

    NRF_LOG_INFO("MONO EPD initialized (152x152, SSD1680).");
}


void epd_mono_clear(epd_mono_color_t color)
{
    memset(m_fb, (color == EPD_MONO_WHITE) ? 0xFF : 0x00, sizeof(m_fb));
}


void epd_mono_set_pixel(uint16_t x, uint16_t y, epd_mono_color_t color)
{
    if ((x >= EPD_MONO_WIDTH) || (y >= EPD_MONO_HEIGHT))
    {
        return;
    }

#if EPD_MONO_MIRROR_X
    x = (uint16_t)(EPD_MONO_WIDTH - 1U - x);
#endif

    uint32_t index = (uint32_t)y * (EPD_MONO_WIDTH / 8) + (x / 8);
    uint8_t  mask  = (uint8_t)(0x80U >> (x & 7));

    if (color == EPD_MONO_WHITE)
    {
        m_fb[index] |= mask;
    }
    else
    {
        m_fb[index] &= (uint8_t)~mask;
    }
}


void epd_mono_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, epd_mono_color_t color)
{
    uint16_t x_end = (uint16_t)(x + w);
    uint16_t y_end = (uint16_t)(y + h);

    if (x_end > EPD_MONO_WIDTH)
    {
        x_end = EPD_MONO_WIDTH;
    }
    if (y_end > EPD_MONO_HEIGHT)
    {
        y_end = EPD_MONO_HEIGHT;
    }

    for (uint16_t py = y; py < y_end; py++)
    {
        for (uint16_t px = x; px < x_end; px++)
        {
            epd_mono_set_pixel(px, py, color);
        }
    }
}


static void epd_mono_full_prepare(void)
{
    epd_mono_hw_reset();

    epd_mono_write_cmd(0x12); /* SW reset */
    if (!epd_mono_wait_busy(EPD_MONO_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("MONO EPD full prepare busy timeout.");
    }
}


void epd_mono_show_full(void)
{
    /*
     * Reset the controller before a full update so the full waveform always
     * runs from a clean state even after many partial refreshes.
     */
    epd_mono_full_prepare();
    epd_mono_write_frame();
    epd_mono_update_full();

    /*
     * A full update replaces the active fast LUT in the controller. Reload
     * the fast/partial LUT (without updating the panel) and synchronize both
     * RAM planes with the frame now on screen, so the next partial update has
     * a clean baseline and does not leave ghosting.
     */
    epd_mono_fast_mode1_init();
    epd_mono_write_cmd(0x3C);
    epd_mono_write_data_byte(0x05);
    epd_mono_write_frame();
    epd_mono_write_old_frame();

    NRF_LOG_INFO("MONO EPD full refresh done (partial baseline restored).");
}


void epd_mono_show_fast1(void)
{
    epd_mono_fast_mode1_init();
    epd_mono_write_frame();
    epd_mono_update_fast();
    NRF_LOG_INFO("MONO EPD fast mode 1 done.");
}


void epd_mono_show_fast2(void)
{
    epd_mono_fast_mode2_init();
    epd_mono_write_frame();
    epd_mono_update_fast();
    NRF_LOG_INFO("MONO EPD fast mode 2 done.");
}


void epd_mono_prepare_partial(void)
{
    epd_mono_fast_mode1_init();
    epd_mono_display_clear();
    epd_mono_update_fast();
    epd_mono_clear_r26h();
    NRF_LOG_INFO("MONO EPD partial mode ready.");
}


void epd_mono_show_partial(void)
{
    epd_mono_write_frame();
    epd_mono_update_partial();
    /* Keep the previous-frame RAM plane in sync for the next partial update. */
    epd_mono_write_old_frame();
    NRF_LOG_INFO("MONO EPD partial refresh done.");
}


void epd_mono_sleep(void)
{
    epd_mono_write_cmd(0x10);
    epd_mono_write_data_byte(0x01);
    nrf_delay_ms(200);
    NRF_LOG_INFO("MONO EPD deep sleep.");
}


#if EPD_MONO_TEST_MODE

static void epd_mono_test_dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL      |= DWT_CTRL_CYCCNTENA_Msk;
    DWT->CYCCNT     = 0;
}


static uint32_t epd_mono_test_ms_since(uint32_t start)
{
    uint32_t cycles_per_ms = SystemCoreClock / 1000U;

    return (DWT->CYCCNT - start) / cycles_per_ms;
}


static void epd_mono_test_pattern_a(void)
{
    epd_mono_clear(EPD_MONO_WHITE);
    epd_mono_fill_rect(0, 0, EPD_MONO_WIDTH, 2, EPD_MONO_BLACK);
    epd_mono_fill_rect(0, EPD_MONO_HEIGHT - 2, EPD_MONO_WIDTH, 2, EPD_MONO_BLACK);
    epd_mono_fill_rect(0, 0, 2, EPD_MONO_HEIGHT, EPD_MONO_BLACK);
    epd_mono_fill_rect(EPD_MONO_WIDTH - 2, 0, 2, EPD_MONO_HEIGHT, EPD_MONO_BLACK);
    epd_mono_fill_rect(20, 20, 40, 40, EPD_MONO_BLACK);
}


static void epd_mono_test_pattern_b(void)
{
    epd_mono_clear(EPD_MONO_WHITE);
    epd_mono_fill_rect(0, 0, EPD_MONO_WIDTH, 2, EPD_MONO_BLACK);
    epd_mono_fill_rect(0, EPD_MONO_HEIGHT - 2, EPD_MONO_WIDTH, 2, EPD_MONO_BLACK);
    epd_mono_fill_rect(0, 0, 2, EPD_MONO_HEIGHT, EPD_MONO_BLACK);
    epd_mono_fill_rect(EPD_MONO_WIDTH - 2, 0, 2, EPD_MONO_HEIGHT, EPD_MONO_BLACK);
    epd_mono_fill_rect(92, 92, 40, 40, EPD_MONO_BLACK);
}


static void epd_mono_test_pattern_c(void)
{
    epd_mono_clear(EPD_MONO_WHITE);

    for (uint16_t y = 0; y < EPD_MONO_HEIGHT; y += 16)
    {
        for (uint16_t x = 0; x < EPD_MONO_WIDTH; x += 16)
        {
            if (((x / 16) + (y / 16)) & 1)
            {
                epd_mono_fill_rect(x, y, 16, 16, EPD_MONO_BLACK);
            }
        }
    }
}


void epd_mono_test_run(void)
{
    uint32_t start;

    epd_mono_test_dwt_init();
    NRF_LOG_INFO("MONO EPD TEST start");

    epd_mono_init();

    epd_mono_test_pattern_a();
    start = DWT->CYCCNT;
    epd_mono_show_full();
    NRF_LOG_INFO("MONO EPD TEST full: %u ms", epd_mono_test_ms_since(start));

    nrf_delay_ms(2000);

    epd_mono_prepare_partial();
    epd_mono_test_pattern_b();
    start = DWT->CYCCNT;
    epd_mono_show_partial();
    NRF_LOG_INFO("MONO EPD TEST partial 1: %u ms", epd_mono_test_ms_since(start));

    nrf_delay_ms(1500);

    epd_mono_test_pattern_c();
    start = DWT->CYCCNT;
    epd_mono_show_partial();
    NRF_LOG_INFO("MONO EPD TEST partial 2: %u ms", epd_mono_test_ms_since(start));

    nrf_delay_ms(1500);

    epd_mono_test_pattern_b();
    start = DWT->CYCCNT;
    epd_mono_show_partial();
    NRF_LOG_INFO("MONO EPD TEST partial 3: %u ms", epd_mono_test_ms_since(start));

    epd_mono_sleep();
    NRF_LOG_INFO("MONO EPD TEST done");
}

#endif /* EPD_MONO_TEST_MODE */

#endif /* EPD_MONO_ENABLE */
