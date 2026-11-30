#include "usb_dfu_device.h"
#include "bsp/usb_dfu.h"
#include "dfu_flash.h"
#include "main.h"
#include "usbd_core.h"
#include "usbd_ctlreq.h"
#include "usbd_ioreq.h"

#define DFU_TRANSFER_SIZE 1024U
#define DFU_FUNCTIONAL_DESC 0x21U
#define MS_OS_VENDOR_CODE 0x20U

enum
{
    DFU_DNLOAD = 1, DFU_UPLOAD, DFU_GETSTATUS, DFU_CLRSTATUS, DFU_GETSTATE, DFU_ABORT,
};
enum
{
    DFU_IDLE = 2, DFU_DNLOAD_SYNC, DFU_DNBUSY, DFU_DNLOAD_IDLE,
    DFU_MANIFEST_SYNC, DFU_MANIFEST, DFU_UPLOAD_IDLE = 9, DFU_ERROR,
};
enum
{
    DFU_OK = 0, DFU_ERR_WRITE = 3, DFU_ERR_ERASE = 4, DFU_ERR_ADDRESS = 8,
    DFU_ERR_NOTDONE = 9, DFU_ERR_STALLEDPKT = 15,
};
enum { DFUSE_SET_ADDRESS = 0x21, DFUSE_ERASE = 0x41 };

static USBD_HandleTypeDef usb;
static uint32_t address;
static uint16_t transfer_length;
static uint16_t transfer_block;
static volatile uint8_t state;
static uint8_t status;
static bool await_status_tx;
static volatile bool operation_ready;
static volatile bool reset_ready;

static uint8_t transfer[DFU_TRANSFER_SIZE] __attribute__((aligned(4)));
static uint8_t reply[6] __attribute__((aligned(4)));
static uint8_t string_desc[USBD_MAX_STR_DESC_SIZ] __attribute__((aligned(4)));
static uint8_t lang_id[] __attribute__((aligned(4))) = {4, USB_DESC_TYPE_STRING, 0x09, 0x04};

static uint8_t device_desc[] __attribute__((aligned(4))) = {
    // USB 2.10 让主机查询 BOS，设备版本升到 1.01 以区分旧版枚举记录。
    18, USB_DESC_TYPE_DEVICE, 0x10, 0x02, 0, 0, 0, USB_MAX_EP0_SIZE,
    0x83, 0x04, 0x11, 0xDF, 0x01, 0x01, 0, USBD_IDX_PRODUCT_STR, 0, 1,
};

// DFU 是单接口设备，兼容 ID 和接口 GUID 直接放在 MS OS 2.0 描述符集的设备层。
// Windows 根据 WINUSB 加载系统驱动，浏览器通过接口 GUID 打开设备。
static struct __attribute__((packed)) {
    uint8_t header[10];
    uint8_t compatible_id[20];
    uint8_t property_header[8];
    uint16_t property_name[21];
    uint16_t data_length;
    uint16_t guid[40];
} ms_os_desc __attribute__((aligned(4))) = {
    .header = {10, 0, 0, 0, 0, 0, 3, 6, sizeof(ms_os_desc), 0},
    .compatible_id = {20, 0, 3, 0, 'W', 'I', 'N', 'U', 'S', 'B'},
    // REG_MULTI_SZ 使用 UTF-16LE，GUID 字符串末尾有两个空字符。
    .property_header = {132, 0, 4, 0, 7, 0, 42, 0},
    .property_name = u"DeviceInterfaceGUIDs",
    .data_length = 80,
    .guid = u"{BA131D6D-B0DB-49D1-A859-DF30030CDBF6}\0",
};
_Static_assert(sizeof(ms_os_desc) == 162, "MS OS 2.0 descriptor size");

static uint8_t bos_desc[] __attribute__((aligned(4))) = {
    5, USB_DESC_TYPE_BOS, 33, 0, 1,
    28, 0x10, 0x05, 0,  // Microsoft OS 2.0 Platform Capability
    0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C,
    0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F,
    0, 0, 3, 6, sizeof(ms_os_desc), 0, MS_OS_VENDOR_CODE, 0,
};

static uint8_t *DFU_BosDesc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    *length = sizeof(bos_desc);
    return bos_desc;
}
static uint8_t config_desc[] __attribute__((aligned(4))) = {
    9, USB_DESC_TYPE_CONFIGURATION, 27, 0, 1, 1, 0, 0x80, 50,
    // 接口 0，Alternate 0，DFU Mode，控制传输全部走 EP0。
    9, USB_DESC_TYPE_INTERFACE, 0, 0, 0, 0xFE, 1, 2, USBD_IDX_INTERFACE_STR,
    9, DFU_FUNCTIONAL_DESC, 0x03, 0xFF, 0x00,
    LOBYTE(DFU_TRANSFER_SIZE), HIBYTE(DFU_TRANSFER_SIZE), 0x1A, 0x01,
};

static uint8_t *DFU_DeviceDesc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    *length = sizeof(device_desc);
    return device_desc;
}

static uint8_t *DFU_ConfigDesc(uint16_t *length)
{
    *length = sizeof(config_desc);
    return config_desc;
}

static uint8_t *DFU_LangDesc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    *length = sizeof(lang_id);
    return lang_id;
}

static uint8_t *DFU_ProductDesc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    USBD_GetString((uint8_t *)"cfox68 USB DFU", string_desc, length);
    return string_desc;
}

static uint8_t *DFU_InterfaceDesc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    // DfuSe 内存描述只发布 Sector 2-4，g 表示可读、可擦、可写。
    USBD_GetString((uint8_t *)"@Internal Flash /0x08008000/02*016Kg,01*064Kg",
                   string_desc, length);
    return string_desc;
}

static USBD_DescriptorsTypeDef descriptors = {
    .GetDeviceDescriptor = DFU_DeviceDesc,
    .GetLangIDStrDescriptor = DFU_LangDesc,
    .GetProductStrDescriptor = DFU_ProductDesc,
    .GetInterfaceStrDescriptor = DFU_InterfaceDesc,
    .GetBOSDescriptor = DFU_BosDesc,
};

static uint8_t DFU_ClassInit(USBD_HandleTypeDef *device, uint8_t config)
{
    (void)device;
    (void)config;
    operation_ready = false;
    await_status_tx = false;
    address = DFU_APP_START;
    status = DFU_OK;
    state = DFU_IDLE;
    return USBD_OK;
}

static uint8_t DFU_ClassDeInit(USBD_HandleTypeDef *device, uint8_t config)
{
    return DFU_ClassInit(device, config);
}

static uint32_t DFU_BlockAddress(uint16_t block)
{
    return address + ((uint32_t)block - 2U) * DFU_TRANSFER_SIZE;
}

static uint8_t DFU_Reject(USBD_HandleTypeDef *device, USBD_SetupReqTypedef *req)
{
    if ((req->bmRequest & USB_REQ_TYPE_MASK) == USB_REQ_TYPE_CLASS &&
        state != DFU_DNBUSY && state != DFU_MANIFEST_SYNC && state != DFU_MANIFEST)
    {
        status = DFU_ERR_STALLEDPKT;
        state = DFU_ERROR;
    }
    USBD_CtlError(device, req);
    return USBD_FAIL;
}

static uint8_t DFU_GetStatus(USBD_HandleTypeDef *device)
{
    uint32_t wait_ms = 0;
    if (state == DFU_DNLOAD_SYNC)
    {
        state = DFU_DNBUSY;
        await_status_tx = true;
        wait_ms = transfer_block == 0U ? (transfer[0] == DFUSE_ERASE ? 1500U : 5U) : 60U;
    }
    else if (state == DFU_DNBUSY || state == DFU_MANIFEST_SYNC)
    {
        wait_ms = 10U;
    }

    reply[0] = status;
    reply[1] = LOBYTE(wait_ms);
    reply[2] = HIBYTE(wait_ms);
    reply[3] = 0;
    reply[4] = state;
    reply[5] = 0;
    return USBD_CtlSendData(device, reply, sizeof(reply));
}

static uint8_t DFU_Upload(USBD_HandleTypeDef *device, USBD_SetupReqTypedef *req)
{
    uint16_t length = req->wLength;
    if ((state != DFU_IDLE && state != DFU_UPLOAD_IDLE) ||
        length == 0U || length > sizeof(transfer) || req->wValue == 1U)
        return DFU_Reject(device, req);

    if (req->wValue == 0U)
    {
        transfer[0] = 0x00;  // 查询支持的 DfuSe 命令
        transfer[1] = DFUSE_SET_ADDRESS;
        transfer[2] = DFUSE_ERASE;
        if (length > 3U)
            length = 3U;
    }
    else
    {
        uint32_t addr = DFU_BlockAddress(req->wValue);
        if (addr >= DFU_APP_END)
            length = 0;
        else
        {
            if (length > DFU_APP_END - addr)
                length = (uint16_t)(DFU_APP_END - addr);
            DFU_FlashRead(addr, transfer, length);
        }
    }

    state = length < req->wLength ? DFU_IDLE : DFU_UPLOAD_IDLE;
    return USBD_CtlSendData(device, transfer, length);
}

static uint8_t DFU_Setup(USBD_HandleTypeDef *device, USBD_SetupReqTypedef *req)
{
    // Windows 枚举时通过 EP0 读取描述符，此时还没有进入 DFU 传输。
    if (req->bmRequest == 0xC0U && req->bRequest == MS_OS_VENDOR_CODE &&
        req->wIndex == 7U && req->wValue == 0U && req->wLength > 0U)
        return USBD_CtlSendData(device, (uint8_t *)&ms_os_desc, MIN(req->wLength, sizeof(ms_os_desc)));

    if (req->wIndex != 0U)
        return DFU_Reject(device, req);

    if (req->bmRequest == 0x81U)
    {
        if (req->bRequest == USB_REQ_GET_STATUS && req->wValue == 0U && req->wLength == 2U)
        {
            reply[0] = 0;
            reply[1] = 0;
            return USBD_CtlSendData(device, reply, 2);
        }
        if (req->bRequest == USB_REQ_GET_INTERFACE && req->wLength == 1U)
        {
            reply[0] = 0;
            return USBD_CtlSendData(device, reply, 1);
        }
        if (req->bRequest == USB_REQ_GET_DESCRIPTOR && req->wValue == (DFU_FUNCTIONAL_DESC << 8))
            return USBD_CtlSendData(device, config_desc + 18, MIN(req->wLength, 9U));
    }
    if (req->bmRequest == 0x01U && req->bRequest == USB_REQ_SET_INTERFACE &&
        req->wValue == 0U && req->wLength == 0U)
        return USBD_OK;

    if (req->bmRequest == 0xA1U)
    {
        if (req->bRequest == DFU_GETSTATUS && req->wValue == 0U && req->wLength == sizeof(reply))
            return DFU_GetStatus(device);
        if (req->bRequest == DFU_GETSTATE && req->wValue == 0U && req->wLength == 1U)
        {
            reply[0] = state;
            return USBD_CtlSendData(device, reply, 1);
        }
        if (req->bRequest == DFU_UPLOAD)
            return DFU_Upload(device, req);
    }
    if (req->bmRequest == 0x21U)
    {
        if (req->bRequest == DFU_DNLOAD && (state == DFU_IDLE || state == DFU_DNLOAD_IDLE) &&
            req->wLength <= sizeof(transfer) && req->wValue != 1U)
        {
            transfer_block = req->wValue;
            transfer_length = req->wLength;
            if (transfer_length == 0U)
            {
                // 主机显式提交升级，请主循环写入最后一个向量字。
                state = DFU_MANIFEST_SYNC;
                operation_ready = true;
                return USBD_OK;
            }
            return USBD_CtlPrepareRx(device, transfer, transfer_length);
        }
        if (req->wValue == 0U && req->wLength == 0U &&
            ((req->bRequest == DFU_CLRSTATUS && state == DFU_ERROR) ||
             (req->bRequest == DFU_ABORT && (state == DFU_IDLE || state == DFU_DNLOAD_IDLE ||
                                            state == DFU_DNLOAD_SYNC || state == DFU_UPLOAD_IDLE))))
        {
            status = DFU_OK;
            state = DFU_IDLE;
            return USBD_OK;
        }
    }
    return DFU_Reject(device, req);
}

static uint8_t DFU_RxReady(USBD_HandleTypeDef *device)
{
    (void)device;
    state = DFU_DNLOAD_SYNC;
    return USBD_OK;
}

static uint8_t DFU_TxSent(USBD_HandleTypeDef *device)
{
    // 先把 GETSTATUS 回给电脑，再在主循环里擦写 Flash。
    if (device->request.bRequest == DFU_GETSTATUS && device->request.bmRequest == 0xA1U)
    {
        if (await_status_tx)
        {
            await_status_tx = false;
            operation_ready = true;
        }
        if (reply[4] == DFU_MANIFEST)
            reset_ready = true;
    }
    return USBD_OK;
}

static USBD_ClassTypeDef dfu_class = {
    .Init = DFU_ClassInit,
    .DeInit = DFU_ClassDeInit,
    .Setup = DFU_Setup,
    .EP0_TxSent = DFU_TxSent,
    .EP0_RxReady = DFU_RxReady,
    .GetFSConfigDescriptor = DFU_ConfigDesc,
};

static uint8_t DFU_Program(void)
{
    if (transfer_block != 0U)
        return DFU_FlashWrite(DFU_BlockAddress(transfer_block), transfer, transfer_length)
               ? DFU_OK : DFU_ERR_WRITE;

    if (transfer_length != 5U)
        return DFU_ERR_STALLEDPKT;  // 只接受指定地址的擦除，拒绝整片擦除

    uint32_t addr = (uint32_t)transfer[1] | ((uint32_t)transfer[2] << 8) |
                    ((uint32_t)transfer[3] << 16) | ((uint32_t)transfer[4] << 24);
    if (addr < DFU_APP_START || addr >= DFU_APP_END)
        return DFU_ERR_ADDRESS;
    if (transfer[0] == DFUSE_ERASE)
        return DFU_FlashErase(addr) ? DFU_OK : DFU_ERR_ERASE;
    if (transfer[0] != DFUSE_SET_ADDRESS)
        return DFU_ERR_STALLEDPKT;

    address = addr;
    return DFU_OK;
}

bool DFU_USB_Poll(void)
{
    if (operation_ready)
    {
        // Flash 操作期间保留 SysTick，暂停 USB IRQ 防止重枚举覆盖接收缓冲区。
        HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
        if (operation_ready && state == DFU_DNBUSY)
        {
            status = DFU_Program();
            state = status == DFU_OK ? DFU_DNLOAD_IDLE : DFU_ERROR;
        }
        else if (operation_ready && state == DFU_MANIFEST_SYNC)
        {
            status = DFU_FlashFinish() ? DFU_OK : DFU_ERR_NOTDONE;
            state = status == DFU_OK ? DFU_MANIFEST : DFU_ERROR;
        }
        operation_ready = false;
        HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
    }
    return reset_ready;
}

void DFU_USB_Start(void)
{
    if (USBD_Init(&usb, &descriptors, 0U) != USBD_OK ||
        USBD_RegisterClass(&usb, &dfu_class) != USBD_OK ||
        USBD_Start(&usb) != USBD_OK)
        Error_Handler();
}

void DFU_USB_Stop(void)
{
    USBD_Stop(&usb);
}
