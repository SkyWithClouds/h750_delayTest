#include "board.h"
#include "usbh_core.h"
#include "usbh_ctlreq.h"
#include "usbh_pipes.h"

#define CHANNELS 12U
static USBH_HandleTypeDef host;
static HCD_HandleTypeDef hcd;
static Endpoint ep;
static uint8_t input_pipe = 0xff;
static uint8_t input[PACKET] __attribute__((aligned(4)));
static uint8_t descriptor[HID_LIMIT] __attribute__((aligned(4)));
static uint32_t session;
static uint32_t submission, submitted_tick;
static volatile bool unplugged, connected;
static bool initialized, aborted;
volatile bool streaming, sof_seen;
volatile uint32_t sof_tick;
volatile uint8_t enum_stage;
Ring queue;
Poll poller;

static USBH_StatusTypeDef usb_status(HAL_StatusTypeDef s) {
    return s == HAL_OK ? USBH_OK : USBH_FAIL;
}
USBH_StatusTypeDef USBH_LL_Init(USBH_HandleTypeDef *h) {
    if (!host_permitted())
        return USBH_FAIL;
    __HAL_RCC_GPIOA_CLK_ENABLE();
    GPIO_InitTypeDef g = {.Pin = GPIO_PIN_11 | GPIO_PIN_12,
                          .Mode = GPIO_MODE_AF_PP,
                          .Speed = GPIO_SPEED_FREQ_VERY_HIGH,
                          .Alternate = GPIO_AF10_OTG2_FS};
    HAL_GPIO_Init(GPIOA, &g);
    HAL_PWREx_EnableUSBVoltageDetector();
    __HAL_RCC_USB2_OTG_FS_CLK_ENABLE();
    hcd.Instance = USB2_OTG_FS;
    hcd.pData = h;
    h->pData = &hcd;
    hcd.Init.Host_channels = CHANNELS;
    hcd.Init.speed = HCD_SPEED_FULL;
    hcd.Init.dma_enable = DISABLE;
    hcd.Init.phy_itface = HCD_PHY_EMBEDDED;
    hcd.Init.Sof_enable = ENABLE;
    hcd.Init.low_power_enable = DISABLE;
    hcd.Init.vbus_sensing_enable = DISABLE;
    hcd.Init.use_external_vbus = DISABLE;
    if (HAL_HCD_Init(&hcd) != HAL_OK)
        return USBH_FAIL;
    USBH_LL_SetTimer(h, HAL_HCD_GetCurrentFrame(&hcd));
    HAL_NVIC_SetPriority(OTG_FS_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
    initialized = true;
    return USBH_OK;
}
USBH_StatusTypeDef USBH_LL_DeInit(USBH_HandleTypeDef *h) {
    (void)h;
    return usb_status(HAL_HCD_DeInit(&hcd));
}
USBH_StatusTypeDef USBH_LL_Start(USBH_HandleTypeDef *h) {
    (void)h;
    return initialized ? usb_status(HAL_HCD_Start(&hcd)) : USBH_FAIL;
}
USBH_StatusTypeDef USBH_LL_Stop(USBH_HandleTypeDef *h) {
    (void)h;
    return usb_status(HAL_HCD_Stop(&hcd));
}
USBH_StatusTypeDef USBH_LL_ResetPort(USBH_HandleTypeDef *h) {
    (void)h;
    return usb_status(HAL_HCD_ResetPort(&hcd));
}
USBH_SpeedTypeDef USBH_LL_GetSpeed(USBH_HandleTypeDef *h) {
    (void)h;
    return (USBH_SpeedTypeDef)HAL_HCD_GetCurrentSpeed(&hcd);
}
uint32_t USBH_LL_GetLastXferSize(USBH_HandleTypeDef *h, uint8_t pipe) {
    (void)h;
    return HAL_HCD_HC_GetXferCount(&hcd, pipe);
}
USBH_StatusTypeDef USBH_LL_DriverVBUS(USBH_HandleTypeDef *h, uint8_t state) {
    // Board 5 V is hard wired. Do not touch a GPIO or assume port power changed.
    (void)h;
    (void)state;
    return USBH_OK;
}
USBH_StatusTypeDef USBH_LL_OpenPipe(USBH_HandleTypeDef *h, uint8_t pipe, uint8_t num,
                                    uint8_t address, uint8_t speed, uint8_t type, uint16_t mps) {
    (void)h;
    if (pipe >= CHANNELS || !mps || mps > PACKET)
        return USBH_FAIL;
    return usb_status(HAL_HCD_HC_Init(&hcd, pipe, num, address, speed, type, mps));
}
USBH_StatusTypeDef USBH_LL_ClosePipe(USBH_HandleTypeDef *h, uint8_t pipe) {
    (void)h;
    return usb_status(HAL_HCD_HC_Halt(&hcd, pipe));
}
USBH_StatusTypeDef USBH_LL_ActivatePipe(USBH_HandleTypeDef *h, uint8_t pipe) {
    (void)h;
    return usb_status(HAL_HCD_HC_Activate(&hcd, pipe));
}
USBH_StatusTypeDef USBH_LL_SubmitURB(USBH_HandleTypeDef *h, uint8_t pipe, uint8_t dir, uint8_t type,
                                     uint8_t token, uint8_t *buf, uint16_t n, uint8_t ping) {
    (void)h;
    return usb_status(HAL_HCD_HC_SubmitRequest(&hcd, pipe, dir, type, token, buf, n, ping));
}
USBH_URBStateTypeDef USBH_LL_GetURBState(USBH_HandleTypeDef *h, uint8_t pipe) {
    (void)h;
    return (USBH_URBStateTypeDef)HAL_HCD_HC_GetURBState(&hcd, pipe);
}
USBH_StatusTypeDef USBH_LL_SetToggle(USBH_HandleTypeDef *h, uint8_t pipe, uint8_t value) {
    (void)h;
    if (hcd.hc[pipe].ep_is_in)
        hcd.hc[pipe].toggle_in = value;
    else
        hcd.hc[pipe].toggle_out = value;
    return USBH_OK;
}
uint8_t USBH_LL_GetToggle(USBH_HandleTypeDef *h, uint8_t pipe) {
    (void)h;
    return hcd.hc[pipe].ep_is_in ? hcd.hc[pipe].toggle_in : hcd.hc[pipe].toggle_out;
}
void USBH_Delay(uint32_t ms) {
    HAL_Delay(ms);
}
void HAL_HCD_SOF_Callback(HCD_HandleTypeDef *h) {
    sof_tick = TIM2->CNT;
    sof_seen = true;
    USBH_LL_IncTimer(h->pData);
}
void HAL_HCD_Connect_Callback(HCD_HandleTypeDef *h) {
    (void)h;
    connected = true;
}
void HAL_HCD_Disconnect_Callback(HCD_HandleTypeDef *h) {
    (void)h;
    streaming = false;
    trip(UNPLUG);
    sof_seen = false;
    connected = false;
    unplugged = true;
}
void HAL_HCD_PortEnabled_Callback(HCD_HandleTypeDef *h) {
    USBH_LL_PortEnabled(h->pData);
}
void HAL_HCD_PortDisabled_Callback(HCD_HandleTypeDef *h) {
    if (streaming) {
        streaming = false;
        trip(USB_FAULT);
    }
    USBH_LL_PortDisabled(h->pData);
}
void HAL_HCD_HC_NotifyURBChange_Callback(HCD_HandleTypeDef *h, uint8_t ch,
                                         HCD_URBStateTypeDef state) {
    const uint32_t stamp = TIM2->CNT;
    if (!streaming || ch != input_pipe || state == URB_IDLE)
        return;
    Transfer status = state == URB_DONE                            ? DATA
                      : state == URB_NOTREADY && !h->hc[ch].ErrCnt ? NAK
                      : state == URB_STALL                         ? STALL
                                                                   : TRANSFER_ERROR;
    uint32_t len = status == DATA ? HAL_HCD_HC_GetXferCount(h, ch) : 0;
    if (!poll_finish(&poller, &queue, submission, status, stamp, HAL_HCD_GetCurrentFrame(h), input,
                     len)) {
        streaming = false;
        trip(OVERFLOW);
    } else if (status == TRANSFER_ERROR || status == STALL) {
        streaming = false;
        trip(USB_FAULT);
    }
}

// Only called from the tail of the USB IRQ (including the software-pended first IN).
// HAL toggles DATA0/1 *after* the callback. Never resubmit from within it.
static void submit(void) {
    if (!streaming || input_pipe >= CHANNELS)
        return;
    // Every active URB is a single IN scheduled for the next SOF.
    if (poller.active && TIM2->CNT - submitted_tick > 3 * TICKS_MS) {
        streaming = false;
        poller.errors++;
        trip(USB_FAULT);
        return;
    }
    USB_OTG_HostChannelTypeDef *channel =
        (USB_OTG_HostChannelTypeDef *)(USB2_OTG_FS_PERIPH_BASE + USB_OTG_HOST_CHANNEL_BASE +
                                       input_pipe * USB_OTG_HOST_CHANNEL_SIZE);
    if ((channel->HCCHAR & USB_OTG_HCCHAR_CHENA) || (channel->HCINT & channel->HCINTMSK))
        return;
    uint16_t frame = HAL_HCD_GetCurrentFrame(&hcd);
    if (!poll_begin(&poller, frame))
        return;
    submission = poller.serial;
    submitted_tick = TIM2->CNT;
    if (HAL_HCD_HC_SubmitRequest(&hcd, input_pipe, 1, EP_TYPE_INTR, 1, input, ep.mps, 0) !=
        HAL_OK) {
        streaming = false;
        trip(USB_FAULT);
    }
}
void OTG_FS_IRQHandler(void) {
    HAL_HCD_IRQHandler(&hcd);
    submit();
}

static USBH_StatusTypeDef input_init(USBH_HandleTypeDef *h) {
    USBH_DeviceTypeDef *dev = &h->device;
    ep = (Endpoint){.vid = dev->DevDesc.idVendor,
                    .pid = dev->DevDesc.idProduct,
                    .full_speed = dev->speed == USBH_SPEED_FULL};
    if (!ep.full_speed || !endpoint_read(&ep, dev->CfgDesc_Raw, dev->CfgDesc.wTotalLength,
                                         dev->CfgDesc.Itf_Desc[0].bInterfaceNumber))
        return USBH_FAIL;
    input_pipe = USBH_AllocPipe(h, ep.in);
    if (input_pipe >= CHANNELS || USBH_OpenPipe(h, input_pipe, ep.in, dev->address, dev->speed,
                                                EP_TYPE_INTR, ep.mps) != USBH_OK)
        return USBH_FAIL;
    return USBH_LL_SetToggle(h, input_pipe, 0);
}
static USBH_StatusTypeDef input_deinit(USBH_HandleTypeDef *h) {
    streaming = false;
    if (input_pipe < CHANNELS) {
        USBH_ClosePipe(h, input_pipe);
        USBH_FreePipe(h, input_pipe);
    }
    input_pipe = 0xff;
    ep = (Endpoint){0};
    return USBH_OK;
}
static USBH_StatusTypeDef input_request(USBH_HandleTypeDef *h) {
    size_t len = 0;
    if (ep.cls == 3 && ep.descriptor_len && ep.descriptor_len <= sizeof descriptor) {
        if (h->RequestState == CMD_SEND) {
            memset(descriptor, 0, sizeof descriptor);
            h->Control.setup.b.bmRequestType = 0x81;
            h->Control.setup.b.bRequest = USB_REQ_GET_DESCRIPTOR;
            h->Control.setup.b.wValue.w = 0x2200;
            h->Control.setup.b.wIndex.w = ep.number;
            h->Control.setup.b.wLength.w = ep.descriptor_len;
        }
        USBH_StatusTypeDef status = USBH_CtlReq(h, descriptor, ep.descriptor_len);
        if (status == USBH_BUSY)
            return USBH_BUSY;
        if (status == USBH_OK)
            len = USBH_LL_GetLastXferSize(h, h->Control.pipe_in);
    }
    Profile profile = profile_read(ep, descriptor, len);
    if (!++session)
        session++;
    ring_init(&queue);
    poll_init(&poller, session, ep.interval);
    meter_attach(&meter, profile, session);
    uint32_t key = lock_irq();
    if (!unplugged && !emergency) {
        streaming = true;
        HAL_NVIC_SetPendingIRQ(OTG_FS_IRQn);
    }
    unlock_irq(key);
    return streaming ? USBH_OK : USBH_FAIL;
}
static USBH_StatusTypeDef noop(USBH_HandleTypeDef *h) {
    (void)h;
    return USBH_OK;
}
static USBH_ClassTypeDef hid = {"Gamepad",     3,    input_init, input_deinit,
                                input_request, noop, noop,       NULL};
static USBH_ClassTypeDef vendor = {"Vendor",      255,  input_init, input_deinit,
                                   input_request, noop, noop,       NULL};
static void user_event(USBH_HandleTypeDef *h, uint8_t event) {
    (void)h;
    if (event == HOST_USER_DISCONNECTION) {
        meter_stop(&meter, UNPLUG);
        ring_init(&queue);
        aborted = false;
    }
}
bool host_init(void) {
    return host_permitted() && USBH_Init(&host, user_event, 0) == USBH_OK && initialized &&
           USBH_RegisterClass(&host, &hid) == USBH_OK &&
           USBH_RegisterClass(&host, &vendor) == USBH_OK && USBH_Start(&host) == USBH_OK;
}
void host_service(void) {
    if (!initialized)
        return;
    if (unplugged) {
        unplugged = false;
        USBH_LL_Disconnect(&host);
    } else if (connected) {
        connected = false;
        USBH_LL_Connect(&host);
    }
    if (host.gState != HOST_ABORT_STATE)
        enum_stage = (uint8_t)host.gState;
    USBH_Process(&host);
    if (host.gState == HOST_ABORT_STATE && !aborted) {
        aborted = true;
        streaming = false;
        meter_stop(&meter, ENUM_FAILED);
    }
}
