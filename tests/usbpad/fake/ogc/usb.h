#ifndef FAKE_OGC_USB_H
#define FAKE_OGC_USB_H
#define USB_CLASS_HID					0x03
#define USB_DT_REPORT					0x22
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
#ifndef FAKE_USB_CUSTOM_IMPL
static inline s32 USB_Initialize(void){return 0;}
static inline s32 USB_Deinitialize(void){return 0;}
static inline s32 USB_OpenDevice(s32 a,u16 b,u16 c,s32*d){(void)a;(void)b;(void)c;(void)d;return -1;}
static inline s32 USB_CloseDevice(s32*a){fake_close_calls++; if(a)*a=-1; return 0;}
static inline s32 USB_GetDescriptors(s32 a,usb_devdesc*b){(void)a;(void)b;return -1;}
static inline void USB_FreeDescriptors(usb_devdesc*a){(void)a;}
static inline s32 USB_GetHIDDescriptor(s32 a,u8 b,usb_hiddesc*c,u32 d){(void)a;(void)b;(void)c;(void)d;return -1;}
static inline s32 USB_GetGenericDescriptor(s32 a,u8 b,u8 c,u8 d,void*e,u32 f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return -1;}
static inline s32 USB_GetReportDescriptorSize(s32 a,u8 b){(void)a;(void)b;return -1;}
static inline s32 USB_GetReportDescriptor(s32 a,u8 b,void*c,u16 d){(void)a;(void)b;(void)c;(void)d;return -1;}
static inline s32 USB_WriteCtrlMsg(s32 a,u8 b,u8 c,u16 d,u16 e,u16 f,void*g){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;return 0;}
static inline s32 USB_ReadIntrMsgAsync(s32 a,u8 b,u16 c,void*d,usbcallback e,void*f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return 0;}
static inline s32 USB_WriteIntrMsgAsync(s32 a,u8 b,u16 c,void*d,usbcallback e,void*f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return 0;}
static inline s32 USB_DeviceRemovalNotifyAsync(s32 a,usbcallback b,void*c){(void)a;(void)b;(void)c;return 0;}
static inline s32 USB_ClearHalt(s32 a,u8 b){(void)a;(void)b;return 0;}
static inline s32 USB_GetDeviceList(usb_device_entry*a,u8 b,u8 c,u8*d){(void)a;(void)b;(void)c;*d=0;return 0;}
#endif
#endif
