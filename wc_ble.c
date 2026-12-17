#include "wc_ble.h"

#include <string.h>

#include "app_error.h"
#include "app_timer.h"
#include "ble_gap.h"
#include "ble_gatts.h"
#include "nrf_log.h"
#include "nrf_sdh_ble.h"

#include "wc_app.h"
#include "wc_battery.h"
#include "wc_book.h"
#include "wc_flash.h"
#include "wc_media.h"
#include "wc_ota.h"
#include "wc_store.h"

#define WC_BLE_UUID_SERVICE     0x0001U
#define WC_BLE_UUID_CMD         0x0002U
#define WC_BLE_UUID_RSP         0x0003U
#define WC_BLE_UUID_PROGRESS    0x0004U
#define WC_BLE_UUID_INFO        0x0005U
#define WC_BLE_UUID_DATA        0x0006U

#define WC_BLE_UUID_BAS_SERVICE 0x180FU
#define WC_BLE_UUID_BAS_LEVEL   0x2A19U

#define WC_BLE_MAX_VALUE        20U
#define WC_BLE_PROGRESS_LEN     2U
#define WC_BLE_INFO_LEN         5U

#define WC_BLE_CMD_GET_INFO     0x01U
#define WC_BLE_CMD_GET_PROGRESS 0x02U
#define WC_BLE_CMD_ENTER_SCREENSAVER 0x06U
#define WC_BLE_CMD_GET_SCREENSAVER   0x07U
#define WC_BLE_CMD_SET_SCREENSAVER   0x08U
#define WC_BLE_CMD_BEGIN_UPLOAD      0x10U
#define WC_BLE_CMD_END_UPLOAD        0x11U
#define WC_BLE_CMD_ABORT_UPLOAD      0x12U
#define WC_BLE_CMD_LIST_BOOKS        0x13U
#define WC_BLE_CMD_DELETE_BOOK       0x15U
#define WC_BLE_CMD_GET_BOOK_TITLE    0x16U
#define WC_BLE_CMD_GET_STORAGE       0x17U
#define WC_BLE_CMD_GET_BOOK_META     0x19U
#define WC_BLE_CMD_SS_IMAGE_BEGIN    0x20U
#define WC_BLE_CMD_SS_IMAGE_END      0x21U
#define WC_BLE_CMD_SS_IMAGE_DELETE   0x22U
#define WC_BLE_CMD_MEDIA_ABORT       0x26U
#define WC_BLE_CMD_GET_FW_VERSION    0x18U
#define WC_BLE_CMD_OTA_BEGIN         0x30U
#define WC_BLE_CMD_OTA_END           0x31U
#define WC_BLE_CMD_OTA_ABORT         0x32U
#define WC_BLE_CMD_DEBUG             0x7FU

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
static uint16_t m_bas_service_handle;
static uint16_t m_battery_handle;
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


static uint32_t uptime_ms(void)
{
    uint32_t ticks = app_timer_cnt_get();

    return (uint32_t)(((uint64_t)ticks * 1000U) / APP_TIMER_TICKS(1000));
}


static uint32_t add_characteristic(uint16_t uuid,
                                   uint8_t  props_read,
                                   uint8_t  props_write,
                                   uint8_t  props_notify,
                                   uint16_t max_len,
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
    attr.max_len = max_len;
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


static uint32_t add_battery_level_characteristic(uint8_t level)
{
    ble_uuid_t char_uuid;
    char_uuid.type = BLE_UUID_TYPE_BLE;
    char_uuid.uuid = WC_BLE_UUID_BAS_LEVEL;

    ble_gatts_char_md_t char_md;
    memset(&char_md, 0, sizeof(char_md));
    char_md.char_props.read = 1;

    ble_gatts_attr_md_t attr_md;
    memset(&attr_md, 0, sizeof(attr_md));
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr_md.read_perm);
    BLE_GAP_CONN_SEC_MODE_SET_OPEN(&attr_md.write_perm);
    attr_md.vloc = BLE_GATTS_VLOC_STACK;
    attr_md.vlen = 0;

    ble_gatts_attr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.p_uuid = &char_uuid;
    attr.p_attr_md = &attr_md;
    attr.init_len = 1U;
    attr.max_len = 1U;
    attr.p_value = &level;

    ble_gatts_char_handles_t handles;
    uint32_t err = sd_ble_gatts_characteristic_add(m_bas_service_handle,
                                                   &char_md,
                                                   &attr,
                                                   &handles);
    if (err == NRF_SUCCESS)
    {
        m_battery_handle = handles.value_handle;
    }

    return err;
}


static void put_u16_le(uint8_t * p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}


static uint16_t make_progress(uint8_t * buffer)
{
    const wc_app_t * app = wc_app_state();

    buffer[0] = 3U; /* protocol version 3: device status only */
    buffer[1] = (uint8_t)((app->screensaver ? 1U : 0U) |
                          (app->screensaver_enabled ? 2U : 0U));

    return WC_BLE_PROGRESS_LEN;
}


static uint16_t make_info(uint8_t * buffer)
{
    const wc_app_t * app = wc_app_state();
    uint32_t flash_kb = wc_flash_size_bytes() / 1024U;

    buffer[0] = 3U; /* protocol version 3: device info only */
    put_u16_le(&buffer[1], app->book->count);
    put_u16_le(&buffer[3], (uint16_t)flash_kb);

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
    uint8_t battery = (uint8_t)WC_BATTERY_LEVEL_PERCENT;

    set_value(m_progress_handle, buffer, make_progress(buffer));
    set_value(m_info_handle, buffer, make_info(buffer));
    set_value(m_battery_handle, &battery, 1U);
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

    if ((handle == m_rsp_handle) || (handle == m_progress_handle))
    {
        NRF_LOG_INFO("BLE: notify 0x%02X len=%u err=0x%08X t=%u.",
                     (unsigned)handle, (unsigned)len, (unsigned)err,
                     (unsigned)uptime_ms());
    }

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
            send_response(response, 2U);
            wc_ble_notify_progress();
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

            if ((m_cmd_len >= 5U) && !wc_media_upload_active() &&
                !wc_ota_active())
            {
                uint32_t total = (uint32_t)m_cmd[1] |
                                 ((uint32_t)m_cmd[2] << 8) |
                                 ((uint32_t)m_cmd[3] << 16) |
                                 ((uint32_t)m_cmd[4] << 24);
                ok = wc_book_begin_upload(total);
            }
            else if ((m_cmd_len >= 3U) && !wc_media_upload_active() &&
                     !wc_ota_active())
            {
                uint16_t total = (uint16_t)((uint16_t)m_cmd[1] |
                                            ((uint16_t)m_cmd[2] << 8));
                ok = wc_book_begin_upload(total);
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_END_UPLOAD:
        {
            NRF_LOG_INFO("BLE: END begin t=%u.", (unsigned)uptime_ms());
            bool ok = wc_book_finish_upload();

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            NRF_LOG_INFO("BLE: upload END response %u t=%u.",
                         (unsigned)ok, (unsigned)uptime_ms());

            if (ok)
            {
                wc_app_adopt_book(wc_book_active());
                NRF_LOG_INFO("BLE: END adopt done t=%u.", (unsigned)uptime_ms());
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
            uint16_t offset = 0U;

            if (m_cmd_len >= 3U)
            {
                offset = (uint16_t)((uint16_t)m_cmd[1] |
                                    ((uint16_t)m_cmd[2] << 8));
            }

            uint16_t total = 0U;
            uint8_t page_count = 0U;
            wc_book_entry_t entries[WC_BOOK_LIST_PAGE_MAX];
            bool ok = wc_book_list_page(offset, WC_BOOK_LIST_PAGE_MAX,
                                        &total, &page_count, entries);

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            uint16_t rsp_len = 2U;

            if (ok)
            {
                response[2] = (uint8_t)total;
                response[3] = (uint8_t)(total >> 8);
                response[4] = (uint8_t)offset;
                response[5] = (uint8_t)(offset >> 8);
                response[6] = page_count;
                rsp_len = 7U;

                for (uint8_t i = 0U; i < page_count; i++)
                {
                    response[rsp_len++] = (uint8_t)entries[i].id;
                    response[rsp_len++] = (uint8_t)(entries[i].id >> 8);
                    response[rsp_len++] = (uint8_t)entries[i].word_count;
                    response[rsp_len++] = (uint8_t)(entries[i].word_count >> 8);
                }
            }

            send_response(response, rsp_len);
            break;
        }

        case WC_BLE_CMD_DELETE_BOOK:
        {
            uint16_t id = 0U;
            bool ok = false;

            if (m_cmd_len >= 3U)
            {
                id = (uint16_t)((uint16_t)m_cmd[1] |
                                ((uint16_t)m_cmd[2] << 8));
                ok = wc_book_delete(id);
            }
            else if (m_cmd_len >= 2U)
            {
                id = m_cmd[1];
                ok = wc_book_delete(id);
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);

            if (ok)
            {
                wc_app_adopt_book(wc_book_active());
            }
            break;
        }

        case WC_BLE_CMD_SS_IMAGE_BEGIN:
        {
            bool ok = false;

            if ((m_cmd_len >= 3U) && !wc_book_upload_active() &&
                !wc_media_upload_active() && !wc_ota_active())
            {
                uint16_t total = (uint16_t)((uint16_t)m_cmd[1] |
                                            ((uint16_t)m_cmd[2] << 8));
                ok = wc_media_begin_image(total);
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_SS_IMAGE_END:
        {
            bool ok = wc_media_finish_image();

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);

            if (ok)
            {
                wc_app_media_changed();
            }
            NRF_LOG_INFO("BLE: screensaver image end %u.", (unsigned)ok);
            break;
        }

        case WC_BLE_CMD_SS_IMAGE_DELETE:
        {
            bool ok = !wc_book_upload_active() && !wc_media_upload_active() &&
                      !wc_ota_active() && wc_media_delete_image();

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);

            if (ok)
            {
                wc_app_media_changed();
            }
            break;
        }

        case WC_BLE_CMD_MEDIA_ABORT:
        {
            if (wc_media_upload_active())
            {
                wc_media_abort_upload();
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_GET_BOOK_TITLE:
        {
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_INVALID;
            uint16_t rsp_len = 2U;
            uint16_t id = 0U;
            uint8_t offset = 0U;
            bool have_id = false;

            if (m_cmd_len >= 4U)
            {
                id = (uint16_t)((uint16_t)m_cmd[1] |
                                ((uint16_t)m_cmd[2] << 8));
                offset = m_cmd[3];
                have_id = true;
            }
            else if (m_cmd_len >= 3U)
            {
                id = m_cmd[1];
                offset = m_cmd[2];
                have_id = true;
            }

            if (have_id && wc_book_has_id(id))
            {
                char title[WC_BOOK_TITLE_MAX + 1U];
                uint16_t title_len = wc_book_copy_title(
                    id, title, (uint16_t)sizeof(title));
                uint16_t chunk_len = 0U;

                if (offset < title_len)
                {
                    chunk_len = (uint16_t)(title_len - offset);

                    if (chunk_len > (WC_BLE_MAX_VALUE - 4U))
                    {
                        chunk_len = (uint16_t)(WC_BLE_MAX_VALUE - 4U);
                    }

                    memcpy(&response[4], &title[offset], chunk_len);
                }

                response[1] = WC_BLE_STATUS_OK;
                response[2] = (uint8_t)title_len;
                response[3] = offset;
                rsp_len = (uint16_t)(4U + chunk_len);
            }

            send_response(response, rsp_len);
            break;
        }

        case WC_BLE_CMD_GET_BOOK_META:
        {
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_INVALID;
            uint16_t rsp_len = 2U;

            if (m_cmd_len >= 6U)
            {
                uint16_t id = (uint16_t)((uint16_t)m_cmd[1] |
                                         ((uint16_t)m_cmd[2] << 8));
                uint8_t field = m_cmd[3];
                uint16_t offset = (uint16_t)((uint16_t)m_cmd[4] |
                                             ((uint16_t)m_cmd[5] << 8));

                if (wc_book_has_id(id))
                {
                    char chunk[WC_BLE_MAX_VALUE - 6U + 1U];
                    uint16_t total = wc_book_copy_meta(id, field, offset,
                                                       chunk,
                                                       (uint16_t)sizeof(chunk));
                    uint16_t chunk_len = (uint16_t)strlen(chunk);

                    if (chunk_len > (WC_BLE_MAX_VALUE - 6U))
                    {
                        chunk_len = (uint16_t)(WC_BLE_MAX_VALUE - 6U);
                    }

                    response[1] = WC_BLE_STATUS_OK;
                    response[2] = (uint8_t)total;
                    response[3] = (uint8_t)(total >> 8);
                    response[4] = (uint8_t)offset;
                    response[5] = (uint8_t)(offset >> 8);
                    if (chunk_len > 0U)
                    {
                        memcpy(&response[6], chunk, chunk_len);
                    }
                    rsp_len = (uint16_t)(6U + chunk_len);
                }
            }

            send_response(response, rsp_len);
            break;
        }

        case WC_BLE_CMD_GET_STORAGE:
        {
            uint32_t total = 0U;
            uint32_t used = 0U;
            uint32_t free_bytes = 0U;
            bool ok = wc_store_get_info(&total, &used, &free_bytes);

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            uint16_t rsp_len = 2U;

            if (ok)
            {
                for (uint8_t i = 0U; i < 4U; i++)
                {
                    response[2U + i] = (uint8_t)(total >> (8U * i));
                    response[6U + i] = (uint8_t)(used >> (8U * i));
                    response[10U + i] = (uint8_t)(free_bytes >> (8U * i));
                }
                rsp_len = 14U;
                NRF_LOG_INFO("BLE: storage total=%u used=%u free=%u.",
                             (unsigned)total, (unsigned)used,
                             (unsigned)free_bytes);
            }

            send_response(response, rsp_len);
            break;
        }

        case WC_BLE_CMD_GET_FW_VERSION:
        {
            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            response[2] = (uint8_t)WC_FW_VERSION_MAJOR;
            response[3] = (uint8_t)WC_FW_VERSION_MINOR;
            response[4] = (uint8_t)WC_FW_VERSION_PATCH;
            response[5] = (uint8_t)WC_OTA_MAX_IMAGE_SIZE;
            response[6] = (uint8_t)(WC_OTA_MAX_IMAGE_SIZE >> 8);
            response[7] = (uint8_t)(WC_OTA_MAX_IMAGE_SIZE >> 16);
            response[8] = (uint8_t)(WC_OTA_MAX_IMAGE_SIZE >> 24);
            send_response(response, 9U);
            break;
        }

        case WC_BLE_CMD_OTA_BEGIN:
        {
            bool ok = false;

            if ((m_cmd_len >= 9U) && !wc_book_upload_active() &&
                !wc_media_upload_active() && !wc_ota_active())
            {
                uint32_t size = (uint32_t)m_cmd[1] |
                                ((uint32_t)m_cmd[2] << 8) |
                                ((uint32_t)m_cmd[3] << 16) |
                                ((uint32_t)m_cmd[4] << 24);
                uint32_t crc = (uint32_t)m_cmd[5] |
                               ((uint32_t)m_cmd[6] << 8) |
                               ((uint32_t)m_cmd[7] << 16) |
                               ((uint32_t)m_cmd[8] << 24);
                ok = wc_ota_begin(size, crc);
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_OTA_END:
        {
            bool ok = wc_ota_finish();

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = ok ? WC_BLE_STATUS_OK : WC_BLE_STATUS_INVALID;
            send_response(response, 2U);
            NRF_LOG_INFO("BLE: OTA END response %u.", (unsigned)ok);
            break;
        }

        case WC_BLE_CMD_OTA_ABORT:
        {
            if (wc_ota_active())
            {
                wc_ota_abort();
            }

            response[0] = command | WC_BLE_RSP_FLAG;
            response[1] = WC_BLE_STATUS_OK;
            send_response(response, 2U);
            break;
        }

        case WC_BLE_CMD_DEBUG:
        {
            uint8_t tag = (m_cmd_len > 1U) ? m_cmd[1] : 0U;
            uint8_t a = (m_cmd_len > 2U) ? m_cmd[2] : 0U;
            uint8_t b = (m_cmd_len > 3U) ? m_cmd[3] : 0U;
            uint8_t c = (m_cmd_len > 4U) ? m_cmd[4] : 0U;

            NRF_LOG_INFO("DBG: t=%u tag=0x%02X a=%u b=%u c=%u",
                         (unsigned)uptime_ms(),
                         (unsigned)tag, (unsigned)a,
                         (unsigned)b, (unsigned)c);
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
                                       WC_BLE_MAX_VALUE, &m_cmd_handle, NULL));
    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_RSP, 0, 0, 1,
                                       WC_BLE_MAX_VALUE, &m_rsp_handle, &m_rsp_cccd_handle));
    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_PROGRESS, 1, 0, 1,
                                       WC_BLE_MAX_VALUE, &m_progress_handle, &m_progress_cccd_handle));
    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_INFO, 1, 0, 0,
                                       WC_BLE_MAX_VALUE, &m_info_handle, NULL));
    APP_ERROR_CHECK(add_characteristic(WC_BLE_UUID_DATA, 0, 1, 0,
                                       240U, &m_data_handle, NULL));

    ble_uuid_t bas_uuid;
    bas_uuid.type = BLE_UUID_TYPE_BLE;
    bas_uuid.uuid = WC_BLE_UUID_BAS_SERVICE;
    err = sd_ble_gatts_service_add(BLE_GATTS_SRVC_TYPE_PRIMARY,
                                   &bas_uuid, &m_bas_service_handle);
    APP_ERROR_CHECK(err);
    APP_ERROR_CHECK(add_battery_level_characteristic(
        (uint8_t)WC_BATTERY_LEVEL_PERCENT));

    NRF_LOG_INFO("BLE: WordCard service ready (service 0x%04X).",
                 (unsigned)WC_BLE_UUID_SERVICE);
    NRF_LOG_INFO("BLE: cmd=0x%04X rsp=0x%04X progress=0x%04X info=0x%04X data=0x%04X.",
                 (unsigned)WC_BLE_UUID_CMD,
                 (unsigned)WC_BLE_UUID_RSP,
                 (unsigned)WC_BLE_UUID_PROGRESS,
                 (unsigned)WC_BLE_UUID_INFO,
                 (unsigned)WC_BLE_UUID_DATA);
    NRF_LOG_INFO("BLE: battery service 0x%04X level=0x%04X value=%u%%.",
                 (unsigned)WC_BLE_UUID_BAS_SERVICE,
                 (unsigned)WC_BLE_UUID_BAS_LEVEL,
                 (unsigned)WC_BATTERY_LEVEL_PERCENT);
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
                wc_book_request_abort();
            }
            if (wc_media_upload_active())
            {
                wc_media_abort_upload();
            }
            if (wc_ota_active())
            {
                wc_ota_request_abort();
            }
            m_conn_handle = BLE_CONN_HANDLE_INVALID;
            m_rsp_notify = false;
            m_progress_notify = false;
            NRF_LOG_INFO("BLE: central disconnected.");
            break;

        case BLE_GATTS_EVT_EXCHANGE_MTU_REQUEST:
            (void)sd_ble_gatts_exchange_mtu_reply(
                p_ble_evt->evt.gatts_evt.conn_handle,
                NRF_SDH_BLE_GATT_MAX_MTU_SIZE);
            break;

        case BLE_GATTS_EVT_HVN_TX_COMPLETE:
            break;

        case BLE_GAP_EVT_CONN_PARAM_UPDATE:
            NRF_LOG_INFO("BLE: conn params min=%u max=%u lat=%u sup=%u t=%u.",
                         (unsigned)p_ble_evt->evt.gap_evt.params.conn_param_update.conn_params.min_conn_interval,
                         (unsigned)p_ble_evt->evt.gap_evt.params.conn_param_update.conn_params.max_conn_interval,
                         (unsigned)p_ble_evt->evt.gap_evt.params.conn_param_update.conn_params.slave_latency,
                         (unsigned)p_ble_evt->evt.gap_evt.params.conn_param_update.conn_params.conn_sup_timeout,
                         (unsigned)uptime_ms());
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

                if ((len > 0U) && (p_write->data[0] == WC_BLE_CMD_END_UPLOAD))
                {
                    NRF_LOG_INFO("BLE: END cmd rx t=%u.", (unsigned)uptime_ms());
                }
            }
            else if ((p_write->handle == m_data_handle) && (p_write->offset == 0U))
            {
                if (wc_ota_active())
                {
                    if (!wc_ota_append_chunk(p_write->data, p_write->len))
                    {
                        NRF_LOG_ERROR("OTA: data rejected.");
                        wc_ota_request_abort();
                    }
                }
                else if (wc_media_upload_active())
                {
                    if (!wc_media_append_chunk(p_write->data, p_write->len))
                    {
                        NRF_LOG_ERROR("BLE: media data rejected.");
                        wc_media_abort_upload();
                    }
                }
                else if (!wc_book_upload_active() ||
                         !wc_book_append_chunk(p_write->data, p_write->len))
                {
                    NRF_LOG_ERROR("BLE: upload data rejected.");
                    wc_book_request_abort();
                }
                else if ((wc_book_upload_received() % 4096U) == 0U)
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
        uint8_t buffer[WC_BLE_MAX_VALUE];
        uint16_t len = make_progress(buffer);

        set_value(m_progress_handle, buffer, len);
        send_notification(m_progress_handle, buffer, len);
    }
}


bool wc_ble_is_connected(void)
{
    return (m_conn_handle != BLE_CONN_HANDLE_INVALID);
}
