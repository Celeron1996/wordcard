/**
 * Minimal nRF52832 + S112 BLE peripheral.
 *
 * This project is a starting point for the WordCard firmware. It brings up the
 * SoftDevice, starts a connectable advertisement and logs over RTT.
 *
 * Board    : PCA10040 (nRF52832 DK)
 * SDK      : nRF5 SDK 17.1.1
 * SoftDevice: S112 7.2.0
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "nrf.h"
#include "nrf_gpio.h"
#include "nrf_sdm.h"
#include "boards.h"

#include "nrf_sdh.h"
#include "nrf_sdh_ble.h"
#include "nrf_sdh_soc.h"

#include "ble.h"
#include "ble_gap.h"

#include "app_error.h"
#include "app_util.h"

#include "nrf_log.h"
#include "nrf_log_ctrl.h"
#include "nrf_log_default_backends.h"

#include "app_timer.h"

#include "wc_app.h"
#include "wc_ble.h"
#include "wc_book.h"
#include "wc_button.h"
#include "wc_flash.h"
#include "wc_media.h"
#include "wc_ota.h"
#include "wc_store.h"
#include "wc_ui.h"

#define APP_BLE_CONN_CFG_TAG    1                                       /**< SoftDevice BLE configuration tag. */
#define APP_BLE_OBSERVER_PRIO   3                                       /**< BLE event observer priority. */
#define DEVICE_NAME             "WordCard"                              /**< Bluetooth device name. */
#define ADV_INTERVAL_MS         100                                     /**< Advertising interval in milliseconds. */
#define LED_STATUS              LED_1                                   /**< LED used to show advertising state (active low). */

static uint8_t m_adv_handle = BLE_GAP_ADV_SET_HANDLE_NOT_SET;

static volatile bool m_second_tick;
APP_TIMER_DEF(m_second_timer);


static void second_tick_handler(void * p_context)
{
    (void)p_context;
    m_second_tick = true;
}

/** Advertising data: flags + complete local name. */
static uint8_t m_adv_data[] =
{
    0x02, BLE_GAP_AD_TYPE_FLAGS, BLE_GAP_ADV_FLAGS_LE_ONLY_GENERAL_DISC_MODE,
    0x09, BLE_GAP_AD_TYPE_COMPLETE_LOCAL_NAME,
    'W', 'o', 'r', 'd', 'C', 'a', 'r', 'd'
};

static void advertising_start(void);


/**@brief Initialize the logger and its default backends (RTT). */
static void log_init(void)
{
    ret_code_t err_code = NRF_LOG_INIT(NULL);
    APP_ERROR_CHECK(err_code);

    NRF_LOG_DEFAULT_BACKENDS_INIT();
}


/**@brief Handle BLE events dispatched by the SoftDevice event handler. */
static void ble_evt_handler(ble_evt_t const * p_ble_evt, void * p_context)
{
    UNUSED_PARAMETER(p_context);
    ret_code_t err_code;

    wc_ble_on_ble_evt(p_ble_evt);

    switch (p_ble_evt->header.evt_id)
    {
        case BLE_GAP_EVT_PHY_UPDATE_REQUEST:
        {
            ble_gap_phys_t const phys =
            {
                .rx_phys = BLE_GAP_PHY_AUTO,
                .tx_phys = BLE_GAP_PHY_AUTO,
            };
            err_code = sd_ble_gap_phy_update(p_ble_evt->evt.gap_evt.conn_handle, &phys);
            APP_ERROR_CHECK(err_code);
        } break;
        case BLE_GAP_EVT_CONNECTED:
            nrf_gpio_pin_set(LED_STATUS); /* LED off: a central is connected. */
            NRF_LOG_INFO("Central connected, conn_handle %u.",
                         p_ble_evt->evt.gap_evt.conn_handle);
            break;

        case BLE_GAP_EVT_DISCONNECTED:
            NRF_LOG_INFO("Central disconnected, reason 0x%02X.",
                         p_ble_evt->evt.gap_evt.params.disconnected.reason);
            advertising_start();
            break;

        default:
            break;
    }
}


/**@brief Enable the SoftDevice and the BLE stack. */
static void ble_stack_init(void)
{
    ret_code_t err_code;

    err_code = nrf_sdh_enable_request();
    APP_ERROR_CHECK(err_code);

    uint32_t ram_start = 0;
    err_code = nrf_sdh_ble_default_cfg_set(APP_BLE_CONN_CFG_TAG, &ram_start);
    APP_ERROR_CHECK(err_code);

    err_code = nrf_sdh_ble_enable(&ram_start);
    APP_ERROR_CHECK(err_code);

    NRF_LOG_INFO("BLE stack enabled, application RAM starts at 0x%08X.", ram_start);

    NRF_SDH_BLE_OBSERVER(m_ble_observer, APP_BLE_OBSERVER_PRIO, ble_evt_handler, NULL);
}


/**@brief Set the GAP device name. */
static void gap_params_init(void)
{
    ble_gap_conn_sec_mode_t sec_mode;

    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&sec_mode);

    APP_ERROR_CHECK(sd_ble_gap_device_name_set(&sec_mode,
                                              (uint8_t const *)DEVICE_NAME,
                                              strlen(DEVICE_NAME)));
}


/**@brief Configure the advertising set once. */
static void advertising_init(void)
{
    ret_code_t err_code;
    ble_gap_adv_params_t adv_params;
    ble_gap_adv_data_t adv_data;

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.properties.type = BLE_GAP_ADV_TYPE_CONNECTABLE_SCANNABLE_UNDIRECTED;
    adv_params.p_peer_addr     = NULL;
    adv_params.filter_policy   = BLE_GAP_ADV_FP_ANY;
    adv_params.interval        = MSEC_TO_UNITS(ADV_INTERVAL_MS, UNIT_0_625_MS);
    adv_params.duration        = 0; /* Advertise until a connection is made. */
    adv_params.primary_phy     = BLE_GAP_PHY_1MBPS;

    memset(&adv_data, 0, sizeof(adv_data));
    adv_data.adv_data.p_data = m_adv_data;
    adv_data.adv_data.len    = (uint16_t)sizeof(m_adv_data);

    err_code = sd_ble_gap_adv_set_configure(&m_adv_handle, &adv_data, &adv_params);
    APP_ERROR_CHECK(err_code);
}


/**@brief Start advertising. */
static void advertising_start(void)
{
    ret_code_t err_code = sd_ble_gap_adv_start(m_adv_handle, APP_BLE_CONN_CFG_TAG);

    if ((err_code != NRF_SUCCESS) && (err_code != NRF_ERROR_INVALID_STATE))
    {
        APP_ERROR_CHECK(err_code);
    }

    nrf_gpio_pin_clear(LED_STATUS); /* LED on: advertising. */
    NRF_LOG_INFO("Advertising started as \"%s\".", DEVICE_NAME);
}


int main(void)
{
    log_init();
    NRF_LOG_INFO("WordCard started, firmware %u.%u.%u.",
                 (unsigned)WC_FW_VERSION_MAJOR,
                 (unsigned)WC_FW_VERSION_MINOR,
                 (unsigned)WC_FW_VERSION_PATCH);

    nrf_gpio_cfg_output(LED_STATUS);
    nrf_gpio_pin_clear(LED_STATUS);

    ble_stack_init();
    gap_params_init();
    wc_ble_init();

    APP_ERROR_CHECK(app_timer_init());
    APP_ERROR_CHECK(app_timer_create(&m_second_timer, APP_TIMER_MODE_REPEATED,
                                     second_tick_handler));
    APP_ERROR_CHECK(app_timer_start(m_second_timer, APP_TIMER_TICKS(1000), NULL));

    wc_flash_init();
    NRF_LOG_FLUSH();
    wc_ota_init();
    wc_store_init();
    wc_book_init();
    wc_media_init();

    wc_app_init();
    wc_ui_init();
    wc_button_init();

    advertising_init();
    advertising_start();

    NRF_LOG_INFO("WordCard UI ready. SW1=right SW2=left; hold 3s=fast browse, both 3s=screensaver.");

    for (;;)
    {
        bool busy = false;
        wc_button_event_t event;

        if (m_second_tick)
        {
            m_second_tick = false;
            wc_app_tick_1s();
        }

        wc_ble_process();
        wc_ota_process();
        wc_book_process_upload();

        while (wc_button_get_event(&event))
        {
            busy = true;
            NRF_LOG_INFO("Button %u gesture %u.",
                         (unsigned)event.id,
                         (unsigned)event.gesture);

            wc_app_handle_button(event.id, event.gesture);
        }

        if (!wc_book_upload_active() && !wc_ota_active())
        {
            wc_app_tick_fast();

            if (wc_app_take_status_dirty())
            {
                wc_ble_notify_progress();
                busy = true;
            }

            if (wc_app_take_dirty())
            {
                wc_ui_render(wc_app_state());
                busy = true;
            }
        }

        if (!busy && (NRF_LOG_PROCESS() == false))
        {
            /* Sleep until the next interrupt. SoftDevice events are handled in
             * interrupt context because NRF_SDH_DISPATCH_MODEL is 0. */
            sd_app_evt_wait();
        }
        else
        {
            (void)NRF_LOG_PROCESS();
        }
    }
}
