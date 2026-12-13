#include "wc_ble.h"

#include <string.h>

#include "app_error.h"
#include "ble_gap.h"
#include "ble_gatts.h"
#include "nrf_log.h"

#include "wc_app.h"
#include "wc_book.h"
#include "wc_flash.h"

#define WC_BLE_UUID_SERVICE     0x0001U
#define WC_BLE_UUID_CMD         0x0002U
#define WC_BLE_UUID_RSP         0x0003U
#define WC_BLE_UUID_PROGRESS    0x0004U
#define WC_BLE_UUID_INFO        0x0005U
#define WC_BLE_UUID_DATA        0x0006U

#define WC_BLE_MAX_VALUE        20U
#define WC_BLE_PROGRESS_LEN     10U
#define WC_BLE_INFO_LEN         7U

#define WC_BLE_CMD_GET_INFO     0x01U
#define WC_BLE_CMD_GET_PROGRESS 0x02U
#define WC_BLE_CMD_SET_FAMILIAR 0x03U
#define WC_BLE_CMD_RESET        0x04U
#define WC_BLE_CMD_ENTER_SCREENSAVER 0x06U
#define WC_BLE_CMD_GET_SCREENSAVER   0x07U
#define WC_BLE_CMD_SET_SCREENSAVER   0x08U
#define WC_BLE_CMD_BEGIN_UPLOAD      0x10U
#define WC_BLE_CMD_END_UPLOAD        0x11U
#define WC_BLE_CMD_ABORT_UPLOAD      0x12U
#define WC_BLE_CMD_LIST_BOOKS        0x13U
#define WC_BLE_CMD_SELECT_BOOK       0x14U
#define WC_BLE_CMD_DELETE_BOOK       0x15U

#define WC_BLE_RSP_FLAG         0x80U
#define WC_BLE_STATUS_OK        0x00U
#define WC_BLE_STATUS_INVALID   0x01U
#define WC_BLE_STATUS_UNSUPPORTED 0x03U

static ble_uuid128_t m_uuid_base =
{
    .uuid128 = { 0x9E, 0x5D, 0x00, 0x00, 0x3B, 0x7C, 0x1A, 0x4F,
                 0x9B, 0x2E, 0x57, 0x6F, 0x72, 0x64, 0x43, 0x41 }
};

static uint8_t  m_uuid_type;
static uint16_t m_service_handle;
static uint16_t m_cmd_handle;
static uint16_t m_rsp_handle;
static uint16_t m_progress_handle;
static uint16_t m_info_handle;
static uint16_t m_data_handle;
static uint16_t m_rsp_cccd_handle;
static uint16_t m_progress_cccd_handle;

static uint16_t m_conn_handle = BLE_CONN_HANDLE_INVALID;
static bool     m_rsp_notify;
static bool     m_progress_notify;

static volatile bool m_cmd_pending;
static uint8_t  m_cmd[WC_BLE_MAX_VALUE];
static uint16_t m_cmd_len;


static uint32_t add_characteristic(uint16_t uuid,
                                   uint8_t  props_read,
                                   uint8_t  props_write,
                                   uint8_t  props_notify,
                                   uint16_t * p_value_handle,
                                   uint16_t * p_cccd_handle)
{
    ble_uuid_t char_uuid;
    char_uuid.type = m_uuid_type;
    char_uuid.uuid = uuid;

    ble_gatts_char_md_t char_md;
    memset(&char_md, 0, sizeof(char_md));
    char_md.char_props.read = props_read;
    char_md.char_props.write = props_write;
    char_md.char_props.write_wo_resp = props_write;
    char_md.char_props.notify = props_notify;

    ble_gatts_attr_md_t cccd_md;
    memset(&cccd_md, 0, sizeof(cccd_md));
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&cccd_md.read_perm);
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&cccd_md.write_perm);
    cccd_md.vloc = BLE_GATTS_VLOC_STACK;

    if (props_notify)
    {
        char_md.p_cccd_md = &cccd_md;
    }

    ble_gatts_attr_md_t attr_md;
    memset(&attr_md, 0, sizeof(attr_md));
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr_md.read_perm);
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr_md.write_perm);
    attr_md.vloc = BLE_GATTS_VLOC_STACK;
    attr_md.vlen = 1;

    ble_gatts_attr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.p_uuid = &char_uuid;
    attr.p_attr_md = &attr_md;
    attr.init_len = 0;
    attr.max_len = WC_BLE_MAX_VALUE;
    attr.p_value = NULL;

    ble_gatts_char_handles_t handles;
    uint32_t err = sd_ble_gatts_characteristic_add(m_service_handle,
                                                   &char_md,
                                                   &attr,
                                                   &handles);
    if (err == NRF_SUCCESS)
    {
        *p_value_handle = handles.value_handle;

        if (props_notify)
        {
            *p_cccd_handle = handles.cccd_handle;
        }
    }

    return err;
}


static uint16_t make_progress(uint8_t * buffer)
{
    const wc_app_t * app = wc_app_state();

    buffer[0] = (uint8_t)app->book->count;
    buffer[1] = (uint8_t)(app->book->count >> 8);
    buffer[2] = (uint8_t)app->index;
    buffer[3] = (uint8_t)(app->index >> 8);
    buffer[4] = (uint8_t)app->mode;
    uint32_t bitmap = wc_app_familiar_bitmap(app);
    buffer[5] = (uint8_t)bitmap;
    buffer[6] = (uint8_t)(bitmap >> 8);
    buffer[7] = (uint8_t)(bitmap >> 16);
    buffer[8] = (uint8_t)(bitmap >> 24);
    buffer[9] = (uint8_t)((app->screensaver ? 1U : 0U) |
                          (app->screensaver_enabled ? 2U : 0U));

    return WC_BLE_PROGRESS_LEN;
}


static uint16_t make_info(uint8_t * buffer)
{
    const wc_app_t * app = wc_app_state();
    uint32_t flash_kb = wc_flash_size_bytes() / 1024U;

    buffer[0] = 1; /* protocol version */
    buffer[1] = (uint8_t)app->book->count;
    buffer[2] = (uint8_t)(app->index + 1U);
    buffer[3] = (uint8_t)app->mode;
    buffer[4] = (uint8_t)wc_app_familiar_count(app);
    buffer[5] = (uint8_t)(flash_kb >> 8);
    buffer[6] = (uint8_t)flash_kb;

    return WC_BLE_INFO_LEN;
}


static void set_value(uint16_t handle, const uint8_t * data, uint16_t len)
{
    if (m_conn_handle == BLE_CONN_HANDLE_INVALID)
    {
        return;
    }

    ble_gatts_value_t value;
    value.len = len;
    value.offset = 0;
    value.p_value = (uint8_t *)data;

    (void)sd_ble_gatts_value_set(m_conn_handle, handle, &value);
}


static void update_values(void)
{
    uint8_t buffer[WC_BLE_MAX_VALUE];

    set_value(m_progress_handle, buffer, make_progress(buffer));
    set_value(m_info_handle, buffer, make_info(buffer));
}


static void send_notification(uint16_t handle, const uint8_t * data, uint16_t len)
{
    if ((m_conn_handle == BLE_CONN_HANDLE_INVALID) || (len > WC_BLE_MAX_VALUE))
    {
        return;
    }

    uint16_t out_len = len;
    ble_gatts_hvx_params_t hvx;
    memset(&hvx, 0, sizeof(hvx));
    hvx.handle = handle;
    hvx.type = BLE_GATT_HVX_NOTIFICATION;
    hvx.offset = 0;
    hvx.p_len = &out_len;
    hvx.p_data = (uint8_t *)data;

    uint32_t err = sd_ble_gatts_hvx(m_conn_handle, &hvx);

    if ((err != NRF_SUCCESS) && (err != NRF_ERROR_INVALID_STATE) &&
        (err != BLE_ERROR_GATTS_SYS_ATTR_MISSING))
    {
        NRF_LOG_WARNING("BLE: notify 0x%02X failed 0x%08X.",
                        (unsigned)handle, (unsigned)err);
    }
}


static void send_response(const uint8_t * data, uint16_t len)
{
    if (m_rsp_notify)
    {
        send_notification(m_rsp_handle, data, len);
    }
}


static void process_command(void)
{
    uint8_t response[WC_BLE_MAX_VALUE];
    uint8_t command = m_cmd[0];

    switch (command)
    {
        case WC_BLE_CMD_GET_INFO:
        {
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            uint16_t info_len = make_info(&response[2]);
            send_response(response, (uint16_t)(info_len + 2U));
            set_value(m_info_handle, &response[2], info_len);
            break;
        }

        case WC_BLE_CMD_GET_PROGRESS:
        {
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            uint16_t progress_len = make_progress(&response[2]);
            send_response(response, (uint16_t)(progress_len + 2U));
            break;
        }

        case WC_BLE_CMD_SET_FAMILIAR:
        {
            bool ok = false;

            if (m_cmd_len >= 4U)
            {
                uint16_t index = (uint16_t)((uint16_t)m_cmd[1] |
                                            ((uint16_t)m_cmd[2] << 8));
                ok = wc_app_set_familiar(index, m_cmd[3] != 0U);
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_RESET:
        {
            wc_app_reset_progress();
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_ENTER_SCREENSAVER:
        {
            wc_app_enter_screensaver();
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_GET_SCREENSAVER:
        {
            bool enabled = false;
            uint16_t timeout_s = 0;
            wc_app_get_screensaver_config(&enabled, &timeout_s);

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            response[2] = enabled ? 1U : 0U;
            response[3] = (uint8_t)timeout_s;
            response[4] = (uint8_t)(timeout_s >> 8);
            send_response(response, 5U);
            break;
        }

        case WC_BLE_CMD_SET_SCREENSAVER:
        {
            bool ok = false;

            if (m_cmd_len >= 4U)
            {
                uint16_t timeout_s = (uint16_t)((uint16_t)m_cmd[2] |
                                                ((uint16_t)m_cmd[3] << 8));
                ok = wc_app_set_screensaver_config(m_cmd[1] != 0U, timeout_s);
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_BEGIN_UPLOAD:
        {
            bool ok = false;

            if (m_cmd_len >= 4U)
            {
                uint16_t total = (uint16_t)((uint16_t)m_cmd[2] |
                                            ((uint16_t)m_cmd[3] << 8));
                ok = wc_book_begin_upload(m_cmd[1], total);
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_END_UPLOAD:
        {
            bool ok = wc_book_finish_upload();

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            NRF_LOG_INFO("BLE: upload END response %u.", (unsigned)ok);

            if (ok)
            {
                wc_app_adopt_book(wc_book_active());
            }
            break;
        }

        case WC_BLE_CMD_ABORT_UPLOAD:
        {
            wc_book_abort_upload();
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_LIST_BOOKS:
        {
            uint8_t mask = 0;
            uint8_t active = 0xFF;
            wc_book_list(&mask, &active);

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            response[2] = mask;
            response[3] = active;
            send_response(response, 4U);
            break;
        }

        case WC_BLE_CMD_SELECT_BOOK:
        {
            bool ok = (m_cmd_len >= 2U) && wc_book_select(m_cmd[1]);

            if (ok)
            {
                wc_app_adopt_book(wc_book_active());
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_DELETE_BOOK:
        {
            uint8_t mask_before = 0;
            uint8_t active_before = 0xFF;
            uint8_t mask_after = 0;
            uint8_t active_after = 0xFF;
            wc_book_list(&mask_before, &active_before);

            bool ok = (m_cmd_len >= 2U) && wc_book_delete(m_cmd[1]);
            wc_book_list(&mask_after, &active_after);

            if (ok && (active_before != active_after))
            {
                wc_app_adopt_book(wc_book_active());
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            break;
        }

        default:
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_UNSUPPORTED;
            send_response(response, 2U);
            break;
    }
}


void wc_ble_init(void)
{
    uint32_t err = sd_ble_uuid_vs_add(&m_uuid_base, &m_uuid_type);
    APP_ERROR_CHECK(err);

    ble_uuid_t service_uuid;
    service_uuid.type = m_uuid_type;
    service_uuid.uuid = WC_BLE_UUID_SERVICE;

    err = sd_ble_gatts_service_add(BLE_GATTS_SRVC_TYPE_PRIMARY,
                                   &service_uuid, &m_service_handle);
    APP_ERROR_CHECK(err);

    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_CMD, 0, 1, 0,
                                       &m_cmd_handle, NULL));
    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_RSP, 0, 0, 1,
                                       &m_rsp_handle, &m_rsp_cccd_handle));
    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_PROGRESS, 1, 0, 1,
                                       &m_progress_handle, &m_progress_cccd_handle));
    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_INFO, 1, 0, 0,
                                       &m_info_handle, NULL));
    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_DATA, 0, 1, 0,
                                       &m_data_handle, NULL));

    NRF_LOG_INFO("BLE: WordCard service ready (service 0x%04X).",
                 (unsigned)WC_BLE_UUID_SERVICE);
    NRF_LOG_INFO("BLE: cmd=0x%04X rsp=0x%04X progress=0x%04X info=0x%04X data=0x%04X.",
                 (unsigned)WC_BLE_UUID_CMD,
                 (unsigned)WC_BLE_UUID_RSP,
                 (unsigned)WC_BLE_UUID_PROGRESS,
                 (unsigned)WC_BLE_UUID_INFO,
                 (unsigned)WC_BLE_UUID_DATA);
}


void wc_ble_on_ble_evt(ble_evt_t const * p_ble_evt)
{
    switch (p_ble_evt->header.evt_id)
    {
        case BLE_GAP_EVT_CONNECTED:
            m_conn_handle = p_ble_evt->evt.gap_evt.conn_handle;
            m_rsp_notify = false;
            m_progress_notify = false;
            update_values();
            NRF_LOG_INFO("BLE: central connected.");
            break;

        case BLE_GAP_EVT_DISCONNECTED:
            if (wc_book_upload_active())
            {
                wc_book_abort_upload();
            }
            m_conn_handle = BLE_CONN_HANDLE_INVALID;
            m_rsp_notify = false;
            m_progress_notify = false;
            NRF_LOG_INFO("BLE: central disconnected.");
            break;

        case BLE_GATTS_EVT_WRITE:
        {
            ble_gatts_evt_write_t const * p_write =
                &p_ble_evt->evt.gatts_evt.params.write;

            if ((p_write->handle == m_rsp_cccd_handle) && (p_write->len >= 1U))
            {
                m_rsp_notify = (p_write->data[0] & 0x01U) != 0U;
            }
            else if ((p_write->handle == m_progress_cccd_handle) && (p_write->len >= 1U))
            {
                m_progress_notify = (p_write->data[0] & 0x01U) != 0U;
                if (m_progress_notify)
                {
                    wc_ble_notify_progress();
                }
            }
            else if ((p_write->handle == m_cmd_handle) && (p_write->offset == 0U))
            {
                uint16_t len = p_write->len;

                if (len > WC_BLE_MAX_VALUE)
                {
                    len = WC_BLE_MAX_VALUE;
                }

                memcpy(m_cmd, p_write->data, len);
                m_cmd_len = len;
                m_cmd_pending = true;
            }
            else if ((p_write->handle == m_data_handle) && (p_write->offset == 0U))
            {
                if (!wc_book_upload_active() ||
                    !wc_book_append_chunk(p_write->data, p_write->len))
                {
                    NRF_LOG_ERROR("BLE: upload data rejected.");
                    wc_book_abort_upload();
                }
                else if ((wc_book_upload_received() % 200U) == 0U)
                {
                    NRF_LOG_INFO("BOOK: data %u bytes.", (unsigned)wc_book_upload_received());
                }
            }
            break;
        }

        default:
            break;
    }
}


void wc_ble_process(void)
{
    if (!m_cmd_pending)
    {
        return;
    }

    m_cmd_pending = false;

    if (m_cmd_len > 0U)
    {
        process_command();
    }
}


void wc_ble_notify_progress(void)
{
    if (m_progress_notify)
    {
        uint8_t buffer[WC_BLE_PROGRESS_LEN];
        uint16_t len = make_progress(buffer);

        set_value(m_progress_handle, buffer, len);
        send_notification(m_progress_handle, buffer, len);
    }
}


bool wc_ble_is_connected(void)
{
    return (m_conn_handle != BLE_CONN_HANDLE_INVALID);
}
