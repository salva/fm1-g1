/* Exercise the public libmtp discovery/list/download path without a USB bus.
 * The host sees only descriptors and bulk packets, never the MTP datasets. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libmtp.h>
#include <libusb-1.0/libusb.h>
#include "mtp.h"

static uint8_t project[12 + 3344] = { 'G','1','W','1', 0x10,0x0d };
static int mtp_read(unsigned key, uint64_t id, unsigned offset,
                    const uint8_t **data, unsigned *length)
{
    assert(key == 1 && id == mtp_catalog[1].id && offset < sizeof project);
    *data = project + offset;
    *length = sizeof project - offset;
    if (*length > MTP_CHUNK) *length = MTP_CHUNK;
    return 1;
}
static void mtp_abort(void) {}

static uint8_t in[64], out[64];
static int in_len = -1, out_len = -1;
static unsigned mtp_usb_epoch(void) { return 1; }
static unsigned mtp_usb_session(void) { return 1; }
static int mtp_usb_rx(unsigned epoch, uint8_t *dst)
{
    if (epoch != mtp_usb_epoch() || out_len < 0) return -1;
    int n = out_len;
    memcpy(dst, out, n);
    out_len = -1;
    return n;
}
static int mtp_usb_tx(unsigned epoch, const uint8_t *src, unsigned n)
{
    if (epoch != mtp_usb_epoch() || in_len >= 0) return 0;
    assert(n <= sizeof in);
    if (n) memcpy(in, src, n);
    in_len = n;
    return 1;
}
static int mtp_usb_event(unsigned epoch, const uint8_t *src, unsigned n)
{
    assert(src && n == 16);
    return epoch == mtp_usb_epoch();
}
#include "mtp_protocol.h"

/* Mirror the BSP's MIDI-last audio function followed by tools/mtp_usb.py.
 * The first bulk pair belongs to MIDI and must never carry an MTP command. */
static const struct libusb_endpoint_descriptor audio_ep = {
    .bEndpointAddress = 0x84, .bmAttributes = 5, .wMaxPacketSize = 920, .bInterval = 1
};
static const struct libusb_endpoint_descriptor midi_ep[] = {
    { .bEndpointAddress = 0x01, .bmAttributes = 2, .wMaxPacketSize = 64 },
    { .bEndpointAddress = 0x81, .bmAttributes = 2, .wMaxPacketSize = 64 }
};
static const struct libusb_endpoint_descriptor mtp_ep[] = {
    { .bEndpointAddress = 0x03, .bmAttributes = 2, .wMaxPacketSize = 64 },
    { .bEndpointAddress = 0x83, .bmAttributes = 2, .wMaxPacketSize = 64 },
    { .bEndpointAddress = 0x82, .bmAttributes = 3, .wMaxPacketSize = 16, .bInterval = 8 }
};
static const struct libusb_interface_descriptor ac = {
    .bInterfaceNumber = 0, .bInterfaceClass = 1, .bInterfaceSubClass = 1
};
static const struct libusb_interface_descriptor stream[] = {
    { .bInterfaceNumber = 1, .bInterfaceClass = 1, .bInterfaceSubClass = 2 },
    { .bInterfaceNumber = 1, .bInterfaceClass = 1, .bInterfaceSubClass = 2,
      .bAlternateSetting = 1, .bNumEndpoints = 1, .endpoint = &audio_ep }
};
static const struct libusb_interface_descriptor midi = {
    .bInterfaceNumber = 2, .bInterfaceClass = 1, .bInterfaceSubClass = 3,
    .bNumEndpoints = 2, .endpoint = midi_ep
};
static const struct libusb_interface_descriptor mtp_if = {
    .bInterfaceNumber = 3, .bInterfaceClass = 6, .bInterfaceSubClass = 1,
    .bInterfaceProtocol = 1, .iInterface = 4, .bNumEndpoints = 3, .endpoint = mtp_ep
};
static const struct libusb_interface interfaces[] = {
    { .altsetting = &ac, .num_altsetting = 1 },
    { .altsetting = stream, .num_altsetting = 2 },
    { .altsetting = &midi, .num_altsetting = 1 },
    { .altsetting = &mtp_if, .num_altsetting = 1 }
};
static struct libusb_config_descriptor config = {
    .bConfigurationValue = 1, .bNumInterfaces = 4, .interface = interfaces
};
static int claimed;
static struct libusb_device { int unused; } device;
static struct libusb_device_handle { int unused; } handle;
static struct libusb_context { int unused; } context;

int libusb_init(libusb_context **ctx)
{
    if (ctx) *ctx = &context;
    return 0;
}
int libusb_set_option(libusb_context *ctx, enum libusb_option option, ...)
{
    (void)ctx; (void)option;
    return 0;
}
ssize_t libusb_get_device_list(libusb_context *ctx, libusb_device ***list)
{
    static libusb_device *devices[] = { &device, NULL };
    (void)ctx;
    *list = devices;
    return 1;
}
void libusb_free_device_list(libusb_device **list, int unref) { (void)list; (void)unref; }
uint8_t libusb_get_bus_number(libusb_device *d) { assert(d == &device); return 1; }
uint8_t libusb_get_device_address(libusb_device *d) { assert(d == &device); return 2; }
int libusb_get_device_descriptor(libusb_device *d, struct libusb_device_descriptor *desc)
{
    assert(d == &device);
    *desc = (struct libusb_device_descriptor){
        .bcdUSB = 0x0110, .idVendor = 0x1209, .idProduct = 0x0001,
        .bNumConfigurations = 1, .bMaxPacketSize0 = 64
    };
    return 0;
}
int libusb_get_config_descriptor(libusb_device *d, uint8_t index,
                                 struct libusb_config_descriptor **desc)
{
    assert(d == &device && !index);
    *desc = &config;
    return 0;
}
int libusb_get_active_config_descriptor(libusb_device *d, struct libusb_config_descriptor **desc)
{
    return libusb_get_config_descriptor(d, 0, desc);
}
void libusb_free_config_descriptor(struct libusb_config_descriptor *desc) { (void)desc; }
int libusb_open(libusb_device *d, libusb_device_handle **h)
{
    assert(d == &device);
    *h = &handle;
    return 0;
}
void libusb_close(libusb_device_handle *h) { assert(h == &handle); }
libusb_device *libusb_get_device(libusb_device_handle *h) { assert(h == &handle); return &device; }
int libusb_get_string_descriptor_ascii(libusb_device_handle *h, uint8_t index,
                                       unsigned char *data, int length)
{
    assert(h == &handle);
    if (index != mtp_if.iInterface || length < 4) return LIBUSB_ERROR_PIPE;
    memcpy(data, "MTP", 4);
    return 3;
}
int libusb_control_transfer(libusb_device_handle *h, uint8_t type, uint8_t request,
                            uint16_t value, uint16_t index, unsigned char *data,
                            uint16_t length, unsigned timeout)
{
    (void)timeout;
    assert(h == &handle);
    if (type == 0x82 && request == LIBUSB_REQUEST_GET_STATUS && !value && length == 2) {
        assert(index == 0x03 || index == 0x83);
        data[0] = data[1] = 0;
        return 2;
    }
    return LIBUSB_ERROR_PIPE;
}
int libusb_kernel_driver_active(libusb_device_handle *h, int i)
{
    assert(h == &handle && i >= 0 && i < 4);
    return i != 3;
}
int libusb_claim_interface(libusb_device_handle *h, int i)
{
    assert(h == &handle && i == 3 && !claimed);
    claimed = 1;
    return 0;
}
int libusb_release_interface(libusb_device_handle *h, int i)
{
    assert(h == &handle && i == 3 && claimed);
    claimed = 0;
    return 0;
}
int libusb_clear_halt(libusb_device_handle *h, unsigned char ep)
{
    assert(h == &handle && (ep == 0x03 || ep == 0x83));
    return 0;
}

int libusb_bulk_transfer(libusb_device_handle *h, unsigned char ep, unsigned char *data,
                         int length, int *done, unsigned timeout)
{
    static uint32_t now;
    assert(h == &handle && claimed && length >= 0);
    *done = 0;
    if (ep == 0x03) {
        assert(out_len < 0 && length <= 64);
        if (length) memcpy(out, data, length);
        out_len = *done = length;
        mtp_poll(++now);
        return 0;
    }
    assert(ep == 0x83);
    /* A host read completes on a short packet (including ZLP) or full buffer. */
    for (unsigned tick = 0; tick < (timeout ? timeout : 5000); tick++) {
        if (in_len < 0) mtp_poll(++now);
        if (in_len < 0) continue;
        int n = in_len;
        in_len = -1;
        if (n > length - *done) return LIBUSB_ERROR_OVERFLOW;
        if (n) memcpy(data + *done, in, n);
        *done += n;
        if (n < 64 || *done == length) return 0;
    }
    return LIBUSB_ERROR_TIMEOUT;
}

static uint16_t receive(void *params, void *priv, uint32_t n, unsigned char *data, uint32_t *put)
{
    unsigned *offset = priv;
    (void)params;
    assert(n <= sizeof project - *offset);
    assert(!memcmp(project + *offset, data, n));
    *offset += n;
    *put = n;
    return LIBMTP_HANDLER_RETURN_OK;
}

int main(void)
{
    for (unsigned i = 12; i < sizeof project; i++) project[i] = i * 37 + (i >> 8);
    mtp_catalog[1] = (MtpEntry){ UINT64_C(0x100000002), sizeof project, fs_name_pack("Mix_2026.G1", 0) };
    mtp_reset();
    LIBMTP_Init();
    LIBMTP_raw_device_t *raw = NULL;
    int count = 0;
    assert(LIBMTP_Detect_Raw_Devices(&raw, &count) == LIBMTP_ERROR_NONE && count == 1);
    LIBMTP_mtpdevice_t *dev = LIBMTP_Open_Raw_Device(raw);
    free(raw);
    assert(dev && dev->storage && claimed);
    LIBMTP_file_t *file = LIBMTP_Get_Filelisting_With_Callback(dev, NULL, NULL);
    if (!file) LIBMTP_Dump_Errorstack(dev);
    assert(file && !file->next && file->item_id && file->storage_id == dev->storage->id);
    assert(!strcmp(file->filename, "Mix_2026.G1") && file->filesize == sizeof project);
    unsigned received = 0;
    assert(!LIBMTP_Get_File_To_Handler(dev, file->item_id, receive, &received, NULL, NULL));
    assert(received == sizeof project);
    printf("libmtp %s: 1209:0001 interface 3 EP3, listed and verified %s (%u bytes)\n",
           LIBMTP_VERSION_STRING, file->filename, received);
    LIBMTP_destroy_file_t(file);
    LIBMTP_Release_Device(dev);
    assert(!claimed);
    return 0;
}
