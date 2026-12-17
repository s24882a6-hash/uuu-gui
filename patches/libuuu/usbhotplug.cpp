/*
* Copyright 2018 NXP.
*
* Redistribution and use in source and binary forms, with or without modification,
* are permitted provided that the following conditions are met:
*
* Redistributions of source code must retain the above copyright notice, this
* list of conditions and the following disclaimer.
*
* Redistributions in binary form must reproduce the above copyright notice,
* this list of conditions and the following disclaimer in the documentation and/or
* other materials provided with the distribution.
*
* Neither the name of the copyright holder nor the names of its
* contributors may be used to endorse or promote products derived from
* this software without specific prior written permission.
*
* THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
* ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
* WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
* DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
* ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
* (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
* LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
* ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
* (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
* SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*
*/

/*
 * Windows libusb don't support hotplug yet
 * Will polling devices list every 100ms
 *
 * ── Local change (uuu-gui) ──────────────────────────────────────────────────
 * Added "platform devices": the host application may register devices it has
 * already opened itself (an Android app gets them from UsbManager). Those take
 * part in enumeration, path/serial filtering and the wait-for-device logic like
 * locally discovered ones, but are never opened or closed through libusb.
 * See usbplatform.h.
 */

#include <thread>
#include <atomic>
#include <mutex>
#include <utility>
#include <algorithm>
#include <stdexcept>
#include <vector>
#include "libusb.h"
#include "liberror.h"
#include "config.h"
#include "cmd.h"
#include "libcomm.h"
#include "libuuu.h"
#include "rominfo.h"
#include "usbplatform.h"
#include "vector"
#include <time.h>
#include <iostream>
#include <chrono>

using chrono::milliseconds;
using chrono::operator ""ms;
using chrono::seconds;
using chrono::operator ""s;

static atomic<seconds> g_wait_usb_timeout{-1s};
static atomic<milliseconds> g_usb_poll_period{200ms};
static atomic<seconds> g_wait_next_usb_timeout{-1s};

enum KnownDeviceState {
	NoKnownDevice,
	KnownDeviceToDo,
	KnownDeviceDone,
	WaitNextKnownDevice,
};
static atomic<KnownDeviceState> g_known_device_state{NoKnownDevice};

class CAutoDeInit
{
public:
	CAutoDeInit()
	{
#if defined(__ANDROID__)
		/* Android apps cannot enumerate /dev/bus/usb (SELinux denies it) and
		 * libusb_init() fails hard on the scan. Devices are handed to us as
		 * file descriptors by the Java UsbManager and wrapped with
		 * libusb_wrap_sys_device(), so turn discovery off entirely — and never
		 * throw from a static constructor, which would abort the app at load. */
		libusb_set_option(nullptr, LIBUSB_OPTION_NO_DEVICE_DISCOVERY);
		if (libusb_init(nullptr) < 0)
			fprintf(stderr, "libuuu: libusb_init failed; only platform devices will work\n");
#else
		if (libusb_init(nullptr) < 0)
				throw runtime_error{ "Call libusb_init failure" };
#endif
	}
	~CAutoDeInit()
	{
		libusb_exit(nullptr);
	}
} g_autoDeInit;

/* ── Platform devices ────────────────────────────────────────────────────── */

struct PlatformDevice
{
	std::string path;
	std::string serial;      // upper-cased, matches the serial filter's compare
	uint16_t vid = 0;
	uint16_t pid = 0;
	uint16_t bcd = 0;
	libusb_device *dev = nullptr;               // owned by `handle`
	libusb_device_handle *handle = nullptr;     // wraps the caller's fd
};

static std::mutex g_platform_mtx;
static std::vector<PlatformDevice> g_platform_devices;

static bool platform_active()
{
	lock_guard<mutex> guard{g_platform_mtx};
	return !g_platform_devices.empty();
}

static bool platform_lookup(libusb_device *dev, PlatformDevice *out)
{
	lock_guard<mutex> guard{g_platform_mtx};
	for (const auto &d : g_platform_devices) {
		if (d.dev == dev) {
			if (out)
				*out = d;
			return true;
		}
	}
	return false;
}

static bool platform_owns_handle(libusb_device_handle *handle)
{
	lock_guard<mutex> guard{g_platform_mtx};
	for (const auto &d : g_platform_devices)
		if (d.handle == handle)
			return true;
	return false;
}

/* Snapshot of the registered devices, each ref'ed; caller unrefs. */
static std::vector<libusb_device *> platform_snapshot()
{
	std::vector<libusb_device *> list;
	lock_guard<mutex> guard{g_platform_mtx};
	for (const auto &d : g_platform_devices) {
		if (!d.dev)
			continue;
		libusb_ref_device(d.dev);
		list.push_back(d.dev);
	}
	return list;
}

int uuu_platform_add_device(const char *path, const char *serial,
			    uint16_t vid, uint16_t pid, uint16_t bcd, int fd)
{
	if (!path || fd < 0)
		return LIBUSB_ERROR_INVALID_PARAM;

	libusb_device_handle *handle = nullptr;
	int r = libusb_wrap_sys_device(nullptr, (intptr_t)fd, &handle);
	if (r < 0 || !handle)
		return r < 0 ? r : LIBUSB_ERROR_OTHER;

	PlatformDevice dev;
	dev.path = path;
	dev.serial = serial ? str_to_upper(std::string(serial)) : std::string();
	dev.vid = vid;
	dev.pid = pid;
	dev.bcd = bcd;
	dev.handle = handle;
	dev.dev = libusb_get_device(handle);

	lock_guard<mutex> guard{g_platform_mtx};
	/* Replace a stale registration for the same path (re-enumeration). */
	for (auto it = g_platform_devices.begin(); it != g_platform_devices.end(); ++it) {
		if (it->path == dev.path) {
			if (it->handle)
				libusb_close(it->handle);
			g_platform_devices.erase(it);
			break;
		}
	}
	g_platform_devices.push_back(dev);
	return 0;
}

int uuu_platform_remove_device(const char *path)
{
	if (!path)
		return LIBUSB_ERROR_INVALID_PARAM;
	lock_guard<mutex> guard{g_platform_mtx};
	for (auto it = g_platform_devices.begin(); it != g_platform_devices.end(); ++it) {
		if (it->path == path) {
			if (it->handle)
				libusb_close(it->handle);   // does not close the app's fd
			g_platform_devices.erase(it);
			return 0;
		}
	}
	return 0;
}

int uuu_platform_clear_devices(void)
{
	lock_guard<mutex> guard{g_platform_mtx};
	for (auto &d : g_platform_devices)
		if (d.handle)
			libusb_close(d.handle);
	g_platform_devices.clear();
	return 0;
}

int uuu_platform_device_count(void)
{
	lock_guard<mutex> guard{g_platform_mtx};
	return static_cast<int>(g_platform_devices.size());
}

/* ── Device list ─────────────────────────────────────────────────────────── */

class CAutoList
{
public:
	libusb_device **list = nullptr;

	CAutoList(libusb_device **list)
	{
		this->list = list;
		m_rc = -1;
	}

	CAutoList(CAutoList &&other)
	{
		this->list = other.list;
		this->m_rc = other.m_rc;
		this->m_platform = other.m_platform;
		other.list = nullptr;
		other.m_platform = false;
	}

	CAutoList()
	{
		if (platform_active()) {
			const std::vector<libusb_device *> snapshot = platform_snapshot();
			m_owned = new libusb_device *[snapshot.size() + 1];
			for (size_t i = 0; i < snapshot.size(); ++i)
				m_owned[i] = snapshot[i];
			m_owned[snapshot.size()] = nullptr;
			list = m_owned;
			m_platform = true;
			m_rc = 0;
			return;
		}
		m_rc = libusb_get_device_list(nullptr, &list);
		if (m_rc < 0) {
			set_last_err_string(std::string("libusb_get_device_list failed: ") +
					    	libusb_strerror(static_cast<libusb_error>(m_rc)));
		}
	}

	~CAutoList()
	{
		if (m_platform) {
			if (list) {
				for (size_t i = 0; list[i]; ++i)
					libusb_unref_device(list[i]);
			}
			delete[] m_owned;
			m_owned = nullptr;
			list = nullptr;
		} else if (list != nullptr) {
			libusb_free_device_list(list, 1);
		}
	}

	CAutoList& operator=(CAutoList &&other)
	{
		this->list = other.list;
		this->m_rc = other.m_rc;
		this->m_platform = other.m_platform;
		other.list = nullptr;
		other.m_platform = false;
		return *this;
	}

	CAutoList& operator=(const CAutoList&) = delete;	// Prevent copy, allow move only
	CAutoList(const CAutoList&) = delete;	// Prevent copy, allow move only

	bool good() const
	{
		return m_rc >= 0;
	}

private:
	int m_rc = 0;
	bool m_platform = false;
	libusb_device **m_owned = nullptr;
};

struct filter {
	vector<string> list;
	mutex lock;

	void push_back(string filter)
	{
		lock_guard<mutex> guard{lock};
		list.emplace_back(std::move(filter));
	}
};

static struct: public filter {
	bool is_valid(const string& path)
	{
		lock_guard<mutex> guard{lock};
		if (list.empty())
			return true;

		auto end = list.end();
		auto pos = find(list.begin(), end, path);
		return pos != end;
	}
} g_filter_usbpath;


static struct: public filter {
	bool is_valid(const string& serial_no)
	{
		lock_guard<mutex> guard{lock};
		if (list.empty())
			return true;

		if (serial_no.empty())
			return false;

		for(auto it: list) {
			if (compare_str(serial_no.substr(0, it.length()), it, true))
				return true;
		}

		return false;
	}
} g_filter_usbserial_no;

struct Timer
{
	using Clock = chrono::steady_clock;
	Clock::time_point start;

	explicit Timer(Clock::time_point start) : start{start} {}
	Timer() : Timer{Clock::now()} {}

	bool is_elapsed(Clock::duration interval) const
	{
		return (Clock::now() - start) >= interval;
	}

	void reset(Clock::time_point start)
	{
		this->start = start;
	}

	void reset()
	{
		reset(Clock::now());
	}
};

#ifdef _MSC_VER
#define TRY_SUDO
#else
#define TRY_SUDO ",Try sudo uuu"
#endif

static string get_device_path(libusb_device *dev)
{
	PlatformDevice pd;
	if (platform_lookup(dev, &pd))
		return pd.path;

	uint8_t path[8];

	int bus = libusb_get_bus_number(dev);

	string_ex str;

	str.format("%d:", bus);

	int ret = libusb_get_port_numbers(dev, path, sizeof(path));
	if (ret < 0)
		return "";

	string_ex s;
	s.format("%d", path[0]);
	str.append(s);

	for (int j = 1; j < ret; j++)
	{
		s.format("%d", path[j]);
		str.append(s);
	}
	return str;
}

#define SERIAL_NO_MAX 512

static string get_device_serial_no(libusb_device *dev, struct libusb_device_descriptor *desc, ConfigItem *item)
{
	PlatformDevice pd;
	if (platform_lookup(dev, &pd))
		return pd.serial;

	string serial;
	struct libusb_device_handle *dev_handle = NULL;
	int sid = desc->iSerialNumber;
	int ret = 0;

	if (!sid) {
		const ROM_INFO *info= search_rom_info(item);
		if (info)
			sid = info->serial_idx;
	}

	serial.resize(SERIAL_NO_MAX);
	libusb_open(dev, &dev_handle);
	if (sid && dev_handle)
		ret = libusb_get_string_descriptor_ascii(dev_handle, sid, (unsigned char*)serial.c_str(), SERIAL_NO_MAX);
	libusb_close(dev_handle);
	if(ret >= 0)
		serial.resize(ret);

	return str_to_upper(serial);
}

static string get_device_serial_no(libusb_device *dev)
{
	string str;

	struct libusb_device_descriptor desc;
	int r = libusb_get_device_descriptor(dev, &desc);
	if (r < 0) {
		set_last_err_string("failure get device descriptor");
		return str;
	}

	ConfigItem *item = get_config()->find(desc.idVendor, desc.idProduct, desc.bcdDevice);

	return get_device_serial_no(dev, &desc, item);
}

static int open_libusb(libusb_device *dev, void **usb_device_handle)
{
	/* Platform devices are already open: the host application owns the fd. */
	PlatformDevice pd;
	if (platform_lookup(dev, &pd)) {
		if (!pd.handle) {
			set_last_err_string("Platform device handle is gone");
			return -1;
		}
		*usb_device_handle = pd.handle;
		return 0;
	}

	int retry = 10;

	while (retry)
	{
		retry--;

		/* work around windows open device failure 1/10
		 * sometime HID device detect need some time, refresh list
		 * to make sure HID driver installed.
		 *
		 * On linux, udev rules may need some time to kick in,
		 * so also retry on -EACCES.
		 */
		CAutoList l;

		int ret;
		if ((ret = libusb_open(dev, (libusb_device_handle **)(usb_device_handle))) < 0)
		{
			if ((ret != LIBUSB_ERROR_NOT_SUPPORTED && ret != LIBUSB_ERROR_ACCESS)
			    || (retry == 0))
			{
				set_last_err_string("Failure open usb device" TRY_SUDO);
				return -1;
			}
			this_thread::sleep_for(200ms);
		}
		else
		{
			return 0;
		}
	}

	return -1;
}

/**
 Thread function. Didn't call this function directly.
 Unbalance libusb_unref_device.
 Before start thread, need call libusb_ref_device to dev is free

 libusb_get_list()
 libusb_ref_device        // avoid free at libusb_free_list if run_usb_cmd have not open device in time.
 thread start run_usb_cmds;
 libusb_free_list()
*/
static int run_usb_cmds(ConfigItem *item, libusb_device *dev, short bcddevice)
{
	int ret;
	uuu_notify nt;
	nt.type = uuu_notify::NOTIFY_DEV_ATTACH;

	string str;
	str = get_device_path(dev);
	str += "-";
	str += get_device_serial_no(dev);
	nt.str = (char*)str.c_str();
	call_notify(nt);

	CmdUsbCtx ctx;
	ctx.m_config_item = item;
	ctx.m_current_bcd = bcddevice;

	if ((ret = open_libusb(dev, &(ctx.m_dev))))
	{
		nt.type = uuu_notify::NOTIFY_CMD_END;
		nt.status = -1;
		call_notify(nt);
		return ret;
	}

	ret = run_cmds(item->m_protocol.c_str(), &ctx);
	g_known_device_state = KnownDeviceDone;

	nt.type = uuu_notify::NOTIFY_THREAD_EXIT;
	call_notify(nt);

	libusb_unref_device(dev); //ref_device when start thread
	clear_env();
	return ret;
}

static int usb_add(libusb_device *dev)
{
	struct libusb_device_descriptor desc;
	int r = libusb_get_device_descriptor(dev, &desc);
	if (r < 0) {
		set_last_err_string("failure get device descriptor");
		return r;
	}

	string str;
	str = get_device_path(dev);
	if (!g_filter_usbpath.is_valid(str))
		return -1;

	ConfigItem *item = get_config()->find(desc.idVendor, desc.idProduct, desc.bcdDevice);

	if (item)
	{
		string serial = get_device_serial_no(dev, &desc, item);
		if (!g_filter_usbserial_no.is_valid(serial))
			return -1;

		g_known_device_state = KnownDeviceToDo;

		/*
		 * start new thread, need increase dev ref number.
		 * otherwise polling thread, free_device_list free device if open device call after free_device_list. 
		 */
		libusb_ref_device(dev);

		std::thread(run_usb_cmds, item, dev, desc.bcdDevice).detach();
	}
	return 0;
}

static int usb_remove(libusb_device * /*dev*/)
{

	return 0;
}

void compare_list(libusb_device ** old, libusb_device **nw)
{
	libusb_device * dev;
	int i = 0;

	if (old == nullptr)
	{
		while ((dev = nw[i++]) != nullptr)
		{
			usb_add(dev);
		}
		return;
	}

	while ((dev = nw[i++]) != nullptr)
	{
		libusb_device * p;
		int j = 0;
		while ((p = old[j++]) != nullptr)
		{
			if (p == dev)
				break;//find it.
		};
		if (p != dev)
			usb_add(dev);
	}

	i = 0;
	while ((dev = old[i++]) != nullptr)
	{
		libusb_device * p;
		int j = 0;
		while ((p = nw[j++]) != nullptr)
		{
			if (p == dev)
				break;//find it.
		};
		if (p != dev)
			usb_remove(dev);
	}
}

static int check_usb_timeout(Timer& usb_timer)
{
	auto known_device_state = g_known_device_state.load();
	if (known_device_state == KnownDeviceDone)
	{
		g_known_device_state = known_device_state = WaitNextKnownDevice;
		usb_timer.reset();
	}

	auto usb_timeout = g_wait_usb_timeout.load();
	if (usb_timeout >= 0s && known_device_state == NoKnownDevice)
	{
		if (usb_timer.is_elapsed(usb_timeout))
		{
			set_last_err_string("Timeout: Wait for Known USB Device");
			return -1;
		}
	}

	usb_timeout = g_wait_next_usb_timeout.load();
	if (usb_timeout >= 0s && g_known_device_state == WaitNextKnownDevice)
	{
		if (usb_timer.is_elapsed(usb_timeout))
		{
			set_last_err_string("Timeout: Wait for next USB Device");
			return -1;
		}
	}

	return 0;
}

int polling_usb(std::atomic<int>& bexit)
{
	if (run_cmds("CFG:", nullptr))
		return -1;

	Timer usb_timer;

	CAutoList oldlist(nullptr);

	while(!bexit)
	{
		CAutoList newlist;
		if (!newlist.good())
		{
			return -1;
		}

		compare_list(oldlist.list, newlist.list);

		std::swap(oldlist, newlist);

		this_thread::sleep_for(g_usb_poll_period.load());

		if (check_usb_timeout(usb_timer))
			return -1;
	}

	return 0;
}

CmdUsbCtx::~CmdUsbCtx()
{
	if (m_dev)
	{
		/* Platform handles belong to the host application: closing them here
		 * would pull the device out from under it. */
		if (!platform_owns_handle((libusb_device_handle*)m_dev))
			libusb_close((libusb_device_handle*)m_dev);
		m_dev = 0;
	}
}

int CmdUsbCtx::look_for_match_device(const char *pro)
{
	if (run_cmds("CFG:", nullptr))
		return -1;

	Timer usb_timer;

	while (1)
	{
		CAutoList l;

		if (!l.good()) {
			break;
		}

		size_t i = 0;
		libusb_device *dev;

		while ((dev = l.list[i++]) != nullptr)
		{
			struct libusb_device_descriptor desc;
			int r = libusb_get_device_descriptor(dev, &desc);
			if (r < 0) {
				set_last_err_string("failure get device descriptor");
				return -1;
			}
			string str = get_device_path(dev);

			if (!g_filter_usbpath.is_valid(str))
				continue;

			ConfigItem *item = get_config()->find(desc.idVendor, desc.idProduct, desc.bcdDevice);

			string serial_no = get_device_serial_no(dev, &desc, item);
			if (!g_filter_usbserial_no.is_valid(serial_no))
				continue;

			if (item && item->m_protocol == str_to_upper(pro))
			{
				uuu_notify nt;
				nt.type = uuu_notify::NOTIFY_DEV_ATTACH;
				m_config_item = item;
				m_current_bcd = desc.bcdDevice;

				int ret;
				if ((ret = open_libusb(dev, &(m_dev))))
					return ret;

				nt.str = (char*)str.c_str();
				call_notify(nt);

				return 0;
			}
		}

		this_thread::sleep_for(200ms);

		uuu_notify nt;
		nt.type = nt.NOTIFY_WAIT_FOR;
		nt.str = (char*)"Wait for Known USB";
		call_notify(nt);

		if (check_usb_timeout(usb_timer))
			return -1;
	}

	return -1;
}

int uuu_add_usbpath_filter(const char *path)
{
	g_filter_usbpath.push_back(path);
	return 0;
}

int uuu_add_usbserial_no_filter(const char *serial_no)
{
	g_filter_usbserial_no.push_back(serial_no);
	return 0;
}

int uuu_for_each_devices(uuu_ls_usb_devices fn, void *p)
{
	CAutoList l;
	size_t i = 0;
	libusb_device *dev;

	if (!l.good()) {
		return -1;
	}

	while ((dev = l.list[i++]) != nullptr)
	{
		struct libusb_device_descriptor desc;
		int r = libusb_get_device_descriptor(dev, &desc);
		if (r < 0) {
			set_last_err_string("failure get device descriptor");
			return -1;
		}
		string str = get_device_path(dev);

		ConfigItem *item = get_config()->find(desc.idVendor, desc.idProduct, desc.bcdDevice);
		if (item)
		{
			string serial = get_device_serial_no(dev, &desc, item);
			if (fn(str.c_str(), item->m_chip.c_str(), item->m_protocol.c_str(), desc.idVendor, desc.idProduct, desc.bcdDevice, serial.c_str(), p))
			{
				set_last_err_string("call back return error");
				return -1;
			}
		}
	}

	return 0;
}

int uuu_set_wait_timeout(int timeout_in_seconds)
{
	g_wait_usb_timeout = seconds{timeout_in_seconds};
	return 0;
}

void uuu_set_poll_period(int period_in_milliseconds)
{
	g_usb_poll_period = milliseconds{period_in_milliseconds};
}

int uuu_set_wait_next_timeout(int timeout_in_seconds)
{
	g_wait_next_usb_timeout = seconds{timeout_in_seconds};
	return 0;
}