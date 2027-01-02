#ifndef FAKE_OGC_USB_H
#define FAKE_OGC_USB_H
#include <stddef.h>
#define USB_CLASS_HID					0x03
#define USB_SUBCLASS_BOOT				0x01
#define USB_PROTOCOL_KEYBOARD			0x01
#define USB_PROTOCOL_MOUSE				0x02
#define USB_DT_REPORT					0x22
#define USB_REQ_GETPROTOCOL				0x03
#define USB_REQ_SETIDLE					0x0A
#define USB_REQ_SETPROTOCOL				0x0B
#define USB_CTRLTYPE_DIR_HOST2DEVICE	(0<<7)
#define USB_CTRLTYPE_DIR_DEVICE2HOST	(1<<7)
#define USB_CTRLTYPE_TYPE_CLASS			(1<<5)
#define USB_CTRLTYPE_REC_INTERFACE		1
#define USB_REQTYPE_INTERFACE_GET		(USB_CTRLTYPE_DIR_DEVICE2HOST|USB_CTRLTYPE_TYPE_CLASS|USB_CTRLTYPE_REC_INTERFACE)
#define USB_REQTYPE_INTERFACE_SET		(USB_CTRLTYPE_DIR_HOST2DEVICE|USB_CTRLTYPE_TYPE_CLASS|USB_CTRLTYPE_REC_INTERFACE)
#define USB_ENDPOINT_INTERRUPT			0x03
#define USB_ENDPOINT_IN					0x80
typedef struct _usbendpointdesc
{
	u8 bLength;
	u8 bDescriptorType;
	u8 bEndpointAddress;
	u8 bmAttributes;
	u16 wMaxPacketSize;
	u8 bInterval;
} ATTRIBUTE_PACKED usb_endpointdesc;

typedef struct _usbinterfacedesc
{
	u8 bLength;
	u8 bDescriptorType;
	u8 bInterfaceNumber;
	u8 bAlternateSetting;
	u8 bNumEndpoints;
	u8 bInterfaceClass;
	u8 bInterfaceSubClass;
	u8 bInterfaceProtocol;
	u8 iInterface;
	u8 *extra;
	u16 extra_size;
	struct _usbendpointdesc *endpoints;
} ATTRIBUTE_PACKED usb_interfacedesc;

typedef struct _usbconfdesc
{
	u8 bLength;
	u8 bDescriptorType;
	u16 wTotalLength;
	u8 bNumInterfaces;
	u8 bConfigurationValue;
	u8 iConfiguration;
	u8 bmAttributes;
	u8 bMaxPower;
	struct _usbinterfacedesc *interfaces;
} ATTRIBUTE_PACKED usb_configurationdesc;

typedef struct _usbdevdesc
{
	u8  bLength;
	u8  bDescriptorType;
	u16 bcdUSB;
	u8  bDeviceClass;
	u8  bDeviceSubClass;
	u8  bDeviceProtocol;
	u8  bMaxPacketSize0;
	u16 idVendor;
	u16 idProduct;
	u16 bcdDevice;
	u8  iManufacturer;
	u8  iProduct;
	u8  iSerialNumber;
	u8  bNumConfigurations;
	struct _usbconfdesc *configurations;
} ATTRIBUTE_PACKED usb_devdesc;

typedef struct _usbhiddesc
{
	u8 bLength;
	u8 bDescriptorType;
	u16 bcdHID;
	u8 bCountryCode;
	u8 bNumDescriptors;
	struct {
		u8 bDescriptorType;
		u16 wDescriptorLength;
	} ATTRIBUTE_PACKED descr[1];
} ATTRIBUTE_PACKED usb_hiddesc;

typedef struct _usb_device_entry {
	s32 device_id;
	u16 vid;
	u16 pid;
	u32 token;
} usb_device_entry;
typedef s32 (*usbcallback)(s32 result,void *usrdata);
static int fake_close_calls = 0;
typedef struct {
	u8 bmRequestType;
	u8 bmRequest;
	u16 wValue;
	u16 wIndex;
	u16 wLength;
} fake_ctrl_rec_t;
static fake_ctrl_rec_t fake_ctrl_log[16];
static int fake_ctrl_count = 0;
static int fake_get_proto_val = 1;
static s32 fake_get_proto_rc = 1;
static u8 fake_get_cfg_val = 1;
static s32 fake_get_cfg_rc = 0;
static int fake_set_cfg_calls = 0;
static int fake_set_alt_calls = 0;
static int fake_clear_halt_calls = 0;
static int fake_intr_read_calls = 0;
static u16 fake_last_intr_len = 0;
static u8 fake_last_intr_ep = 0;
static usbcallback fake_last_intr_cb = NULL;
static void *fake_last_intr_usr = NULL;
static void *fake_last_intr_buf = NULL;
static int fake_open_ok = 0;
static usb_devdesc fake_devdesc;
static int fake_dev_list_cnt = 0;
static usb_device_entry fake_dev_list[8];

static inline void fake_usb_reset(void) {
	fake_close_calls = 0;
	fake_ctrl_count = 0;
	fake_get_proto_val = 1;
	fake_get_proto_rc = 1;
	fake_get_cfg_val = 1;
	fake_get_cfg_rc = 0;
	fake_set_cfg_calls = 0;
	fake_set_alt_calls = 0;
	fake_clear_halt_calls = 0;
	fake_intr_read_calls = 0;
	fake_last_intr_len = 0;
	fake_last_intr_ep = 0;
	fake_last_intr_cb = NULL;
	fake_last_intr_usr = NULL;
	fake_last_intr_buf = NULL;
	fake_open_ok = 0;
	fake_dev_list_cnt = 0;
}

#ifndef FAKE_USB_CUSTOM_IMPL
static inline s32 USB_Initialize(void){return 0;}
static inline s32 USB_Deinitialize(void){return 0;}
static inline s32 USB_OpenDevice(s32 a,u16 b,u16 c,s32*d){(void)b;(void)c; if(fake_open_ok){*d=a;return 0;} return -1;}
static inline s32 USB_CloseDevice(s32*a){fake_close_calls++; if(a)*a=-1; return 0;}
static inline s32 USB_GetDescriptors(s32 a,usb_devdesc*b){(void)a; if(fake_open_ok){*b=fake_devdesc;return 0;} return -1;}
static inline void USB_FreeDescriptors(usb_devdesc*a){(void)a;}
static inline s32 USB_GetHIDDescriptor(s32 a,u8 b,usb_hiddesc*c,u32 d){(void)a;(void)b;(void)c;(void)d;return -1;}
static inline s32 USB_GetGenericDescriptor(s32 a,u8 b,u8 c,u8 d,void*e,u32 f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return -1;}
static inline s32 USB_GetReportDescriptorSize(s32 a,u8 b){(void)a;(void)b;return -1;}
static inline s32 USB_GetReportDescriptor(s32 a,u8 b,void*c,u16 d){(void)a;(void)b;(void)c;(void)d;return -1;}
static inline s32 USB_GetConfiguration(s32 a,u8*b){(void)a; if(b)*b=fake_get_cfg_val; return fake_get_cfg_rc;}
static inline s32 USB_SetConfiguration(s32 a,u8 b){(void)a;(void)b; fake_set_cfg_calls++; return 0;}
static inline s32 USB_SetAlternativeInterface(s32 a,u8 b,u8 c){(void)a;(void)b;(void)c; fake_set_alt_calls++; return 0;}
static inline s32 USB_WriteCtrlMsg(s32 a,u8 b,u8 c,u16 d,u16 e,u16 f,void*g){
	(void)a;
	if (fake_ctrl_count < 16) {
		fake_ctrl_log[fake_ctrl_count].bmRequestType = b;
		fake_ctrl_log[fake_ctrl_count].bmRequest = c;
		fake_ctrl_log[fake_ctrl_count].wValue = d;
		fake_ctrl_log[fake_ctrl_count].wIndex = e;
		fake_ctrl_log[fake_ctrl_count].wLength = f;
		fake_ctrl_count++;
	}
	if (b == USB_REQTYPE_INTERFACE_GET && c == USB_REQ_GETPROTOCOL && g && f >= 1) {
		if (fake_get_proto_rc >= 0) ((u8*)g)[0] = (u8)fake_get_proto_val;
		return fake_get_proto_rc;
	}
	return 0;
}
static inline s32 USB_ReadIntrMsgAsync(s32 a,u8 b,u16 c,void*d,usbcallback e,void*f){
	(void)a;
	fake_intr_read_calls++;
	fake_last_intr_ep = b;
	fake_last_intr_len = c;
	fake_last_intr_buf = d;
	fake_last_intr_cb = e;
	fake_last_intr_usr = f;
	return 0;
}
static inline s32 USB_WriteIntrMsgAsync(s32 a,u8 b,u16 c,void*d,usbcallback e,void*f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return 0;}
static inline s32 USB_DeviceRemovalNotifyAsync(s32 a,usbcallback b,void*c){(void)a;(void)b;(void)c;return 0;}
static inline s32 USB_ClearHalt(s32 a,u8 b){(void)a;(void)b; fake_clear_halt_calls++; return 0;}
static inline s32 USB_GetDeviceList(usb_device_entry*a,u8 b,u8 c,u8*d){
	(void)c;
	u8 n = (u8)(fake_dev_list_cnt < b ? fake_dev_list_cnt : b);
	for (u8 i = 0; i < n; i++) a[i] = fake_dev_list[i];
	*d = n;
	return 0;
}
#endif
#endif
