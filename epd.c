#include "epd.h"

#if EPD_ENABLE

#include <stddef.h>
#include <string.h>

#include "nrf.h"
#include "nrf_gpio.h"
#include "nrf_delay.h"
#include "nrfx_spim.h"
#include "app_error.h"
#include "nrf_log.h"

#define EPD_SPIM_INSTANCE       1
#define EPD_SCK_PIN             26
#define EPD_MOSI_PIN            27
#define EPD_CS_PIN              25
#define EPD_DC_PIN              24
#define EPD_RST_PIN             23
#define EPD_BUSY_PIN            22

#define EPD_SPI_FREQUENCY       NRF_SPIM_FREQ_2M
#define EPD_SPI_MODE            NRF_SPIM_MODE_0
#define EPD_SPI_BIT_ORDER       NRF_SPIM_BIT_ORDER_MSB_FIRST
#define EPD_SPI_CHUNK_BYTES     240
#define EPD_BUSY_TIMEOUT_MS     30000

static nrfx_spim_t m_spim = NRFX_SPIM_INSTANCE(EPD_SPIM_INSTANCE);
static uint8_t m_fb[EPD_FRAME_BYTES];


static bool epd_wait_busy(uint32_t timeout_ms)
{
    /* The OSPTEK IST7513 panel drives BUSY low while it is busy. */
    while (nrf_gpio_pin_read(EPD_BUSY_PIN) == 0)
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


static void epd_write_cmd(uint8_t cmd)
{
    nrf_gpio_pin_clear(EPD_DC_PIN);

    nrfx_spim_xfer_desc_t desc = NRFX_SPIM_XFER_TX(&cmd, 1);
    APP_ERROR_CHECK(nrfx_spim_xfer(&m_spim, &desc, 0));
}


static void epd_write_data(const uint8_t * p_data, size_t length)
{
    nrf_gpio_pin_set(EPD_DC_PIN);

    while (length > 0)
    {
        uint16_t chunk = (length > EPD_SPI_CHUNK_BYTES) ? EPD_SPI_CHUNK_BYTES : (uint16_t)length;
        nrfx_spim_xfer_desc_t desc = NRFX_SPIM_XFER_TX(p_data, chunk);

        APP_ERROR_CHECK(nrfx_spim_xfer(&m_spim, &desc, 0));

        p_data += chunk;
        length -= chunk;
    }
}


static void epd_write_data_byte(uint8_t data)
{
    epd_write_data(&data, 1);
}


static void epd_hw_reset(void)
{
    nrf_gpio_pin_clear(EPD_RST_PIN);
    nrf_delay_ms(20);
    nrf_gpio_pin_set(EPD_RST_PIN);
    nrf_delay_ms(10);
    nrf_gpio_pin_clear(EPD_RST_PIN);
    nrf_delay_ms(20);
    nrf_gpio_pin_set(EPD_RST_PIN);
    nrf_delay_ms(10);

    (void)epd_wait_busy(EPD_BUSY_TIMEOUT_MS);
    nrf_delay_ms(10);
}


static void epd_panel_init(void)
{
    epd_write_cmd(0xFF);
    epd_write_data_byte(0xA5);

    epd_write_cmd(0xAE);
    epd_write_data_byte(0x10);

    epd_write_cmd(0x31);
    epd_write_data_byte(0x1C);

    epd_write_cmd(0xFF);
    epd_write_data_byte(0xE3);

    epd_write_cmd(0xE9);
    epd_write_data_byte(0x01);

    if (!epd_wait_busy(EPD_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("EPD init busy timeout.");
    }
}


void epd_init(void)
{
    nrf_gpio_cfg_output(EPD_DC_PIN);
    nrf_gpio_cfg_output(EPD_RST_PIN);
    nrf_gpio_pin_set(EPD_DC_PIN);
    nrf_gpio_pin_set(EPD_RST_PIN);

    /* Keep BUSY defined if the panel is not connected. */
    nrf_gpio_cfg_input(EPD_BUSY_PIN, NRF_GPIO_PIN_PULLUP);

    nrfx_spim_config_t config = NRFX_SPIM_DEFAULT_CONFIG;
    config.sck_pin        = EPD_SCK_PIN;
    config.mosi_pin       = EPD_MOSI_PIN;
    config.miso_pin       = NRFX_SPIM_PIN_NOT_USED;
    config.ss_pin         = EPD_CS_PIN;
    config.ss_active_high = false;
    config.frequency      = EPD_SPI_FREQUENCY;
    config.mode           = EPD_SPI_MODE;
    config.bit_order      = EPD_SPI_BIT_ORDER;

    APP_ERROR_CHECK(nrfx_spim_init(&m_spim, &config, NULL, NULL));

    epd_hw_reset();
    epd_panel_init();

    NRF_LOG_INFO("EPD initialized (240x240, IST7513).");
}


void epd_clear(epd_color_t color)
{
    uint8_t packed = (uint8_t)(((uint8_t)color << 4) | ((uint8_t)color & 0x0F));

    memset(m_fb, packed, sizeof(m_fb));
}


void epd_set_pixel(uint16_t x, uint16_t y, epd_color_t color)
{
    if ((x >= EPD_WIDTH) || (y >= EPD_HEIGHT))
    {
        return;
    }

    uint32_t index = (uint32_t)y * (EPD_WIDTH / 2) + (x / 2);
    uint8_t  value = (uint8_t)(color & 0x0F);

    if ((x & 1) == 0)
    {
        m_fb[index] = (uint8_t)((m_fb[index] & 0x0F) | (value << 4));
    }
    else
    {
        m_fb[index] = (uint8_t)((m_fb[index] & 0xF0) | value);
    }
}


void epd_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, epd_color_t color)
{
    uint16_t x_end = (uint16_t)(x + w);
    uint16_t y_end = (uint16_t)(y + h);

    if (x_end > EPD_WIDTH)
    {
        x_end = EPD_WIDTH;
    }
    if (y_end > EPD_HEIGHT)
    {
        y_end = EPD_HEIGHT;
    }

    for (uint16_t py = y; py < y_end; py++)
    {
        for (uint16_t px = x; px < x_end; px++)
        {
            epd_set_pixel(px, py, color);
        }
    }
}


void epd_display(void)
{
    epd_write_cmd(0x10); /* DTM: start frame transfer. */
    epd_write_data(m_fb, sizeof(m_fb));

    epd_write_cmd(0x04); /* PON */
    if (!epd_wait_busy(EPD_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("EPD PON timeout.");
        return;
    }
    nrf_delay_ms(10);

    epd_write_cmd(0x12); /* DRF */
    epd_write_data_byte(0x00);
    nrf_delay_ms(10);
    if (!epd_wait_busy(EPD_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("EPD DRF timeout.");
        return;
    }

    epd_write_cmd(0x02); /* POF */
    epd_write_data_byte(0x00);
    if (!epd_wait_busy(EPD_BUSY_TIMEOUT_MS))
    {
        NRF_LOG_ERROR("EPD POF timeout.");
        return;
    }
    nrf_delay_ms(20);

    NRF_LOG_INFO("EPD refresh done.");
}


void epd_test_pattern(void)
{
    static const epd_color_t colors[6] =
    {
        EPD_COLOR_BLACK,
        EPD_COLOR_WHITE,
        EPD_COLOR_YELLOW,
        EPD_COLOR_RED,
        EPD_COLOR_BLUE,
        EPD_COLOR_GREEN,
    };

    epd_clear(EPD_COLOR_WHITE);

    for (uint32_t i = 0; i < 6; i++)
    {
        uint16_t y = (uint16_t)(i * 40);
        epd_fill_rect(0, y, EPD_WIDTH, 40, colors[i]);

        if (i > 0)
        {
            epd_fill_rect(0, (uint16_t)(y - 1), EPD_WIDTH, 2, EPD_COLOR_BLACK);
        }
    }

    NRF_LOG_INFO("EPD test pattern ready.");
}


void epd_sleep(void)
{
    epd_write_cmd(0x07);
    epd_write_data_byte(0xA5);

    NRF_LOG_INFO("EPD deep sleep.");
}

#if EPD_TEST_MODE

static void epd_test_dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL      |= DWT_CTRL_CYCCNTENA_Msk;
    DWT->CYCCNT     = 0;
}


static uint32_t epd_test_ms_since(uint32_t start)
{
    uint32_t cycles_per_ms = SystemCoreClock / 1000U;

    return (DWT->CYCCNT - start) / cycles_per_ms;
}


static uint32_t epd_test_read_busy(void)
{
    return nrf_gpio_pin_read(EPD_BUSY_PIN) ? 1U : 0U;
}


/* Wait for one complete BUSY pulse, starting from an idle level.
 * Works for either BUSY polarity. */
static uint32_t epd_test_wait_cycle(uint32_t idle_level, uint32_t timeout_ms, bool * p_edge)
{
    uint32_t start     = DWT->CYCCNT;
    bool     saw_busy  = false;

    *p_edge = false;

    for (;;)
    {
        uint32_t elapsed = epd_test_ms_since(start);

        if (elapsed >= timeout_ms)
        {
            *p_edge = saw_busy;
            return elapsed;
        }

        uint32_t level = epd_test_read_busy();

        if (!saw_busy)
        {
            if (level != idle_level)
            {
                saw_busy = true;
                *p_edge  = true;
            }
        }
        else if (level == idle_level)
        {
            return elapsed;
        }

        nrf_delay_ms(1);
    }
}


static void epd_test_full_refresh(void)
{
    bool     edge;
    uint32_t idle;
    uint32_t ms;
    uint32_t total_start = DWT->CYCCNT;

    NRF_LOG_INFO("EPD TEST full start, busy=%u", epd_test_read_busy());

    epd_write_cmd(0x10);
    epd_write_data(m_fb, sizeof(m_fb));

    idle = epd_test_read_busy();
    epd_write_cmd(0x04);
    ms = epd_test_wait_cycle(idle, 10000U, &edge);
    NRF_LOG_INFO("EPD TEST PON: %u ms, idle=%u, edge=%u", ms, idle, edge);
    nrf_delay_ms(10);

    idle = epd_test_read_busy();
    epd_write_cmd(0x12);
    epd_write_data_byte(0x00);
    ms = epd_test_wait_cycle(idle, 40000U, &edge);
    NRF_LOG_INFO("EPD TEST DRF: %u ms, idle=%u, edge=%u", ms, idle, edge);
    nrf_delay_ms(10);

    idle = epd_test_read_busy();
    epd_write_cmd(0x02);
    epd_write_data_byte(0x00);
    ms = epd_test_wait_cycle(idle, 10000U, &edge);
    NRF_LOG_INFO("EPD TEST POF: %u ms, idle=%u, edge=%u", ms, idle, edge);
    nrf_delay_ms(20);

    NRF_LOG_INFO("EPD TEST full total: %u ms", epd_test_ms_since(total_start));
}


static void epd_test_partial_refresh_only(void)
{
    /* Candidate partial sequence for IST7513. The controller datasheet is not
     * available; 0x91/0x90/0x92 are the common EPD partial commands.
     * This test does not send new data: it only checks whether the controller
     * enters a short busy cycle for a window refresh, or falls back to a full
     * refresh / ignores the commands. */
    uint8_t window[8] =
    {
        0x00, 0x50, /* x start 80  */
        0x00, 0xA0, /* x end   160 */
        0x00, 0x50, /* y start 80  */
        0x00, 0xA0, /* y end   160 */
    };

    bool     edge;
    uint32_t idle;
    uint32_t total_start = DWT->CYCCNT;

    idle = epd_test_read_busy();
    NRF_LOG_INFO("EPD TEST partial refresh-only start, busy=%u", idle);

    epd_write_cmd(0x91); /* partial in */
    epd_write_cmd(0x90); /* partial window */
    epd_write_data(window, sizeof(window));
    epd_write_cmd(0x12); /* DRF */
    epd_write_data_byte(0x00);

    uint32_t ms = epd_test_wait_cycle(idle, 40000U, &edge);
    NRF_LOG_INFO("EPD TEST partial refresh-only: %u ms, edge=%u", ms, edge);

    epd_write_cmd(0x92); /* partial out */

    NRF_LOG_INFO("EPD TEST partial total: %u ms", epd_test_ms_since(total_start));
}


void epd_test_run(void)
{
    epd_test_dwt_init();

    NRF_LOG_INFO("EPD TEST start");

    epd_init();
    epd_test_pattern();
    epd_fill_rect(100, 100, 40, 40, EPD_COLOR_RED);

    epd_test_full_refresh();
    epd_test_partial_refresh_only();

    NRF_LOG_INFO("EPD TEST done");
}

#endif /* EPD_TEST_MODE */

#endif /* EPD_ENABLE */
