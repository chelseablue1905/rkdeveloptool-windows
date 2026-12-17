/*
 * Windows Rockusb driver (rockusb.sys) transport backend.
 *
 * The driver ABI is ported from rockchiprs (MIT) windows.rs:
 *  - the device interface path is used as the control pipe handle
 *  - ioctl 0x00220000 returns the USB configuration descriptor
 *  - ioctl 0x8000A000 / 0x8000A004 perform maskrom control downloads
 *  - \PIPE00 / \PIPE01 map to the bulk-in / bulk-out endpoints
 *
 * SPDX-License-Identifier:	GPL-2.0+
 */
#include "RKUsbWin.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <usbioctl.h>
#include <usbspec.h>
#include <vector>
#include <string>
#include <algorithm>

static const GUID kUsbDeviceInterfaceGuid = {
	0xa5dcbf10, 0x6530, 0x11d2,
	{0x90, 0x1f, 0x00, 0xc0, 0x4f, 0xb9, 0x51, 0xed}
};

static const GUID kUsbHubInterfaceGuid = {
	0xf18a0e88, 0xc30c, 0x11d0,
	{0x88, 0x15, 0x00, 0xa0, 0xc9, 0x06, 0xbe, 0xd8}
};

static const DWORD kGetConfiguration = 0x00220000;
static const DWORD kDownload471 = 0x8000A000;
static const DWORD kDownload472 = 0x8000A004;
static const DWORD kMaxBulkTransfer = 1024 * 1024;
static const DWORD kDefaultTimeoutMs = 5000;

struct RockusbInterfaceInfo {
	std::wstring path;
	std::wstring instanceId;
	USHORT vid;
	USHORT pid;
	bool matched;
	USHORT bcdUsb;
	UINT locationID;

	RockusbInterfaceInfo()
		: vid(0), pid(0), matched(false), bcdUsb(0), locationID(0)
	{
	}
};

struct RockusbImpl {
	HANDLE control;
	HANDLE input;
	HANDLE output;
	DWORD inputPacketSize;
	std::wstring path;

	RockusbImpl()
		: control(INVALID_HANDLE_VALUE),
		  input(INVALID_HANDLE_VALUE),
		  output(INVALID_HANDLE_VALUE),
		  inputPacketSize(0)
	{
	}

	~RockusbImpl()
	{
		if (input != INVALID_HANDLE_VALUE)
			CloseHandle(input);
		if (output != INVALID_HANDLE_VALUE)
			CloseHandle(output);
		if (control != INVALID_HANDLE_VALUE)
			CloseHandle(control);
	}

	bool Open(const std::wstring &interfacePath);
};

static void DebugDump(const char *tag, const BYTE *data, DWORD len)
{
	if (!getenv("ROCKUSB_DEBUG"))
		return;
	DWORD n = len < 48 ? len : 48;
	fprintf(stderr, "[rockusb] %s len=%lu ", tag, (unsigned long)len);
	for (DWORD i = 0; i < n; i++)
		fprintf(stderr, "%02x ", data[i]);
	fprintf(stderr, "\n");
}

template <typename Fn>
static bool PerformOverlapped(HANDLE handle, DWORD timeoutMs, Fn start,
	DWORD &actual, DWORD &lastError)
{
	HANDLE event = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!event) {
		lastError = GetLastError();
		return false;
	}
	OVERLAPPED ov;
	memset(&ov, 0, sizeof(ov));
	ov.hEvent = event;

	DWORD transferred = 0;
	BOOL ok = start(&ov, &transferred);
	if (!ok) {
		DWORD err = GetLastError();
		if (err != ERROR_IO_PENDING) {
			lastError = err;
			CloseHandle(event);
			return false;
		}
		DWORD wait = WaitForSingleObject(event, timeoutMs);
		if (wait == WAIT_OBJECT_0) {
			if (!GetOverlappedResult(handle, &ov, &transferred, FALSE)) {
				lastError = GetLastError();
				CloseHandle(event);
				return false;
			}
		} else if (wait == WAIT_TIMEOUT) {
			CancelIoEx(handle, &ov);
			DWORD dummy = 0;
			GetOverlappedResult(handle, &ov, &dummy, TRUE);
			lastError = ERROR_TIMEOUT;
			CloseHandle(event);
			return false;
		} else {
			lastError = GetLastError();
			CancelIoEx(handle, &ov);
			DWORD dummy = 0;
			GetOverlappedResult(handle, &ov, &dummy, TRUE);
			CloseHandle(event);
			return false;
		}
	}
	actual = transferred;
	CloseHandle(event);
	return true;
}

static bool ParseHex4(const wchar_t *s, USHORT &value)
{
	USHORT v = 0;
	for (int i = 0; i < 4; i++) {
		wchar_t c = s[i];
		int d;
		if (c >= L'0' && c <= L'9')
			d = c - L'0';
		else if (c >= L'a' && c <= L'f')
			d = c - L'a' + 10;
		else if (c >= L'A' && c <= L'F')
			d = c - L'A' + 10;
		else
			return false;
		v = (USHORT)((v << 4) | d);
	}
	value = v;
	return true;
}

static bool ParseVidPid(const std::wstring &path, USHORT &vid, USHORT &pid)
{
	std::wstring lower;
	lower.reserve(path.size());
	for (size_t i = 0; i < path.size(); i++) {
		wchar_t c = path[i];
		if (c >= L'A' && c <= L'Z')
			c = (wchar_t)(c - L'A' + L'a');
		lower.push_back(c);
	}
	size_t vpos = lower.find(L"vid_");
	size_t ppos = lower.find(L"pid_");
	if (vpos == std::wstring::npos || ppos == std::wstring::npos)
		return false;
	if (vpos + 8 > lower.size() || ppos + 8 > lower.size())
		return false;
	return ParseHex4(lower.c_str() + vpos + 4, vid) &&
		ParseHex4(lower.c_str() + ppos + 4, pid);
}

static bool EqualsIgnoreCase(const wchar_t *a, const wchar_t *b)
{
	while (*a && *b) {
		wchar_t ca = *a;
		wchar_t cb = *b;
		if (ca >= L'A' && ca <= L'Z')
			ca = (wchar_t)(ca - L'A' + L'a');
		if (cb >= L'A' && cb <= L'Z')
			cb = (wchar_t)(cb - L'A' + L'a');
		if (ca != cb)
			return false;
		a++;
		b++;
	}
	return *a == 0 && *b == 0;
}

static std::wstring InterfacePathToInstanceId(const std::wstring &path)
{
	std::wstring instance = path;
	if (instance.compare(0, 4, L"\\\\?\\") == 0 ||
			instance.compare(0, 4, L"\\??\\") == 0)
		instance = instance.substr(4);
	size_t pos = instance.find(L"#{");
	if (pos != std::wstring::npos)
		instance = instance.substr(0, pos);
	for (size_t i = 0; i < instance.size(); i++) {
		if (instance[i] == L'#')
			instance[i] = L'\\';
	}
	return instance;
}

static bool IsRockusbService(const std::wstring &path)
{
	std::wstring instance = InterfacePathToInstanceId(path);
	DEVINST devInst;
	if (CM_Locate_DevNodeW(&devInst, const_cast<wchar_t *>(instance.c_str()),
			CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
		return false;
	wchar_t service[256];
	ULONG length = sizeof(service);
	if (CM_Get_DevNode_Registry_PropertyW(devInst, CM_DRP_SERVICE, NULL,
			(PBYTE)service, &length, 0) != CR_SUCCESS)
		return false;
	return EqualsIgnoreCase(service, L"Rockusb");
}

static bool EnumerateRockusbInterfaces(std::vector<RockusbInterfaceInfo> &list)
{
	ULONG length = 0;
	CONFIGRET ret = CM_Get_Device_Interface_List_SizeW(&length,
		const_cast<GUID *>(&kUsbDeviceInterfaceGuid), NULL,
		CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
	if (ret != CR_SUCCESS || length == 0)
		return false;
	std::vector<wchar_t> buffer(length, 0);
	ret = CM_Get_Device_Interface_ListW(
		const_cast<GUID *>(&kUsbDeviceInterfaceGuid), NULL,
		&buffer[0], length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
	if (ret != CR_SUCCESS)
		return false;

	const wchar_t *p = &buffer[0];
	while (*p) {
		std::wstring path(p);
		p += path.size() + 1;
		USHORT vid = 0, pid = 0;
		if (!ParseVidPid(path, vid, pid))
			continue;
		if (!IsRockusbService(path))
			continue;
		RockusbInterfaceInfo info;
		info.path = path;
		info.instanceId = InterfacePathToInstanceId(path);
		info.vid = vid;
		info.pid = pid;
		list.push_back(info);
	}
	return true;
}

struct HubInfo {
	std::wstring path;
	std::wstring instanceId;
	std::wstring rootHubId;
};

static bool GetRootHubId(const std::wstring &instanceId, std::wstring &rootId)
{
	DEVINST devInst;
	if (CM_Locate_DevNodeW(&devInst, const_cast<wchar_t *>(instanceId.c_str()),
			CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
		return false;
	for (int depth = 0; depth < 16; depth++) {
		wchar_t buf[512];
		if (CM_Get_Device_IDW(devInst, buf, 512, 0) != CR_SUCCESS)
			return false;
		std::wstring id(buf);
		std::wstring upper;
		upper.reserve(id.size());
		for (size_t i = 0; i < id.size(); i++) {
			wchar_t c = id[i];
			if (c >= L'a' && c <= L'z')
				c = (wchar_t)(c - L'a' + L'A');
			upper.push_back(c);
		}
		if (upper.find(L"ROOT_HUB") != std::wstring::npos) {
			rootId = id;
			return true;
		}
		DEVINST parent;
		if (CM_Get_Parent(&parent, devInst, 0) != CR_SUCCESS)
			return false;
		devInst = parent;
	}
	return false;
}

static bool EnumerateUsbHubs(std::vector<HubInfo> &hubs)
{
	HDEVINFO devInfo = SetupDiGetClassDevsW(&kUsbHubInterfaceGuid, NULL, NULL,
		DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
	if (devInfo == INVALID_HANDLE_VALUE)
		return false;
	SP_DEVICE_INTERFACE_DATA iface;
	iface.cbSize = sizeof(iface);
	for (DWORD idx = 0;
			SetupDiEnumDeviceInterfaces(devInfo, NULL, &kUsbHubInterfaceGuid, idx, &iface);
			idx++) {
		DWORD needed = 0;
		SetupDiGetDeviceInterfaceDetailW(devInfo, &iface, NULL, 0, &needed, NULL);
		if (needed == 0)
			continue;
		std::vector<BYTE> buf(needed, 0);
		PSP_DEVICE_INTERFACE_DETAIL_DATA_W detail =
			(PSP_DEVICE_INTERFACE_DETAIL_DATA_W)&buf[0];
		detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
		if (!SetupDiGetDeviceInterfaceDetailW(devInfo, &iface, detail, needed, &needed, NULL))
			continue;
		HubInfo hub;
		hub.path = detail->DevicePath;
		hub.instanceId = InterfacePathToInstanceId(hub.path);
		if (!GetRootHubId(hub.instanceId, hub.rootHubId))
			hub.rootHubId = hub.instanceId;
		hubs.push_back(hub);
	}
	SetupDiDestroyDeviceInfoList(devInfo);
	return !hubs.empty();
}

static bool ScanHubPorts(const HubInfo &hub, UINT busId,
	std::vector<RockusbInterfaceInfo> &rockusbList)
{
	HANDLE handle = CreateFileW(hub.path.c_str(), GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	if (handle == INVALID_HANDLE_VALUE)
		handle = CreateFileW(hub.path.c_str(), 0,
			FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	if (handle == INVALID_HANDLE_VALUE)
		return false;

	USB_NODE_INFORMATION nodeInfo;
	memset(&nodeInfo, 0, sizeof(nodeInfo));
	nodeInfo.NodeType = UsbHub;
	DWORD bytes = 0;
	if (!DeviceIoControl(handle, IOCTL_USB_GET_NODE_INFORMATION,
			&nodeInfo, sizeof(nodeInfo), &nodeInfo, sizeof(nodeInfo), &bytes, NULL)) {
		CloseHandle(handle);
		return false;
	}
	ULONG portCount = nodeInfo.u.HubInformation.HubDescriptor.bNumberOfPorts;
	for (ULONG port = 1; port <= portCount; port++) {
		DWORD connSize = sizeof(USB_NODE_CONNECTION_INFORMATION_EX) +
			32 * sizeof(USB_PIPE_INFO);
		std::vector<BYTE> connBuf(connSize, 0);
		PUSB_NODE_CONNECTION_INFORMATION_EX conn =
			(PUSB_NODE_CONNECTION_INFORMATION_EX)&connBuf[0];
		conn->ConnectionIndex = port;
		DWORD connBytes = 0;
		if (!DeviceIoControl(handle, IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX,
				conn, connSize, conn, connSize, &connBytes, NULL))
			continue;
		if (conn->ConnectionStatus != DeviceConnected)
			continue;

		USHORT vid = conn->DeviceDescriptor.idVendor;
		USHORT pid = conn->DeviceDescriptor.idProduct;
		std::wstring nodeInstance;
		DWORD nameSize = sizeof(USB_NODE_CONNECTION_NAME) + 512 * sizeof(WCHAR);
		std::vector<BYTE> nameBuf(nameSize, 0);
		PUSB_NODE_CONNECTION_NAME nameReq = (PUSB_NODE_CONNECTION_NAME)&nameBuf[0];
		nameReq->ConnectionIndex = port;
		DWORD nameBytes = 0;
		if (DeviceIoControl(handle, IOCTL_USB_GET_NODE_CONNECTION_NAME,
				nameReq, nameSize, nameReq, nameSize, &nameBytes, NULL) &&
				nameReq->NodeName[0]) {
			nodeInstance = InterfacePathToInstanceId(nameReq->NodeName);
		}

		RockusbInterfaceInfo *target = NULL;
		if (!nodeInstance.empty()) {
			for (size_t i = 0; i < rockusbList.size(); i++) {
				if (!rockusbList[i].matched &&
						EqualsIgnoreCase(rockusbList[i].instanceId.c_str(),
							nodeInstance.c_str())) {
					target = &rockusbList[i];
					break;
				}
			}
		}
		if (!target) {
			for (size_t i = 0; i < rockusbList.size(); i++) {
				if (!rockusbList[i].matched &&
						rockusbList[i].vid == vid && rockusbList[i].pid == pid) {
					target = &rockusbList[i];
					break;
				}
			}
		}
		if (target) {
			target->matched = true;
			target->bcdUsb = conn->DeviceDescriptor.bcdUSB;
			target->locationID = (busId << 8) | (port & 0xff);
		}
	}
	CloseHandle(handle);
	return true;
}

bool RockusbEnumerateDevices(std::vector<ROCKUSB_DEVICE_INFO> &devices)
{
	devices.clear();
	std::vector<RockusbInterfaceInfo> interfaces;
	if (!EnumerateRockusbInterfaces(interfaces) || interfaces.empty())
		return false;

	std::vector<HubInfo> hubs;
	if (EnumerateUsbHubs(hubs)) {
		std::vector<std::wstring> rootIds;
		for (size_t i = 0; i < hubs.size(); i++)
			rootIds.push_back(hubs[i].rootHubId);
		std::sort(rootIds.begin(), rootIds.end());
		rootIds.erase(std::unique(rootIds.begin(), rootIds.end()), rootIds.end());
		for (size_t i = 0; i < hubs.size(); i++) {
			UINT busId = 1;
			for (size_t j = 0; j < rootIds.size(); j++) {
				if (rootIds[j] == hubs[i].rootHubId) {
					busId = (UINT)j + 1;
					break;
				}
			}
			ScanHubPorts(hubs[i], busId, interfaces);
		}
	}

	for (size_t i = 0; i < interfaces.size(); i++) {
		ROCKUSB_DEVICE_INFO info;
		info.interfacePath = interfaces[i].path;
		info.usVid = interfaces[i].vid;
		info.usPid = interfaces[i].pid;
		info.usbcdUsb = interfaces[i].matched ? interfaces[i].bcdUsb : 0;
		info.uiLocationID = interfaces[i].matched ?
			interfaces[i].locationID : (((UINT)(i + 1) << 8) | 1);
		info.iRefCount = 0;
		devices.push_back(info);
	}
	return !devices.empty();
}

void RockusbRefDevice(ROCKUSB_DEVICE_INFO *device)
{
	if (device)
		device->iRefCount++;
}

void RockusbUnrefDevice(ROCKUSB_DEVICE_INFO *device)
{
	if (!device)
		return;
	device->iRefCount--;
	if (device->iRefCount <= 0)
		delete device;
}

static bool ParseRockusbPacketSize(const BYTE *config, DWORD len, DWORD &packetSize)
{
	if (len < 9 || config[0] != 9 || config[1] != 2 || config[4] != 1)
		return false;
	WORD total = (WORD)(config[2] | (config[3] << 8));
	if (total != len)
		return false;

	DWORD offset = 9;
	bool hasInterface = false;
	BYTE epAddr[2] = { 0, 0 };
	DWORD epPacket[2] = { 0, 0 };
	int epCount = 0;
	while (offset < len) {
		DWORD remaining = len - offset;
		if (remaining < 2)
			return false;
		const BYTE *desc = config + offset;
		DWORD descLen = desc[0];
		if (descLen < 2 || descLen > remaining)
			return false;
		if (desc[1] == 4) {
			if (hasInterface || descLen < 9)
				return false;
			if (!(desc[2] == 0 && desc[3] == 0 && desc[4] == 2 &&
					desc[5] == 0xff && desc[6] == 6 && desc[7] == 5))
				return false;
			hasInterface = true;
		} else if (desc[1] == 5 && hasInterface && descLen >= 7) {
			if ((desc[3] & 3) != 2)
				return false;
			if (epCount >= 2)
				return false;
			epAddr[epCount] = desc[2];
			epPacket[epCount] = (DWORD)((desc[4] | (desc[5] << 8)) & 0x07ff);
			epCount++;
		}
		offset += descLen;
	}
	if (epCount != 2 || (epAddr[0] & 0x80) == 0 || (epAddr[1] & 0x80) != 0)
		return false;
	DWORD packet = epPacket[0];
	if (packet == 0 || packet > 1024 || (packet & (packet - 1)) != 0)
		return false;
	packetSize = packet;
	return true;
}

bool RockusbImpl::Open(const std::wstring &interfacePath)
{
	path = interfacePath;
	control = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
		FILE_FLAG_OVERLAPPED, NULL);
	if (control == INVALID_HANDLE_VALUE)
		return false;

	std::vector<BYTE> config(65535, 0);
	DWORD actual = 0, err = 0;
	bool ok = PerformOverlapped(control, kDefaultTimeoutMs,
		[&](OVERLAPPED *ov, DWORD *n) {
			return DeviceIoControl(control, kGetConfiguration, NULL, 0,
				&config[0], (DWORD)config.size(), n, ov);
		}, actual, err);
	if (!ok || actual == 0 || actual > config.size())
		return false;
	if (!ParseRockusbPacketSize(&config[0], actual, inputPacketSize))
		return false;

	std::wstring inputPath = path + L"\\PIPE00";
	input = CreateFileW(inputPath.c_str(), GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
		FILE_FLAG_OVERLAPPED, NULL);
	if (input == INVALID_HANDLE_VALUE)
		return false;

	std::wstring outputPath = path + L"\\PIPE01";
	output = CreateFileW(outputPath.c_str(), GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
		FILE_FLAG_OVERLAPPED, NULL);
	if (output == INVALID_HANDLE_VALUE)
		return false;
	return true;
}

CRockusbDevice::CRockusbDevice()
	: m_pImpl(NULL)
{
}

CRockusbDevice::~CRockusbDevice()
{
	Close();
}

void CRockusbDevice::Close()
{
	if (m_pImpl) {
		RockusbImpl *impl = (RockusbImpl *)m_pImpl;
		delete impl;
		m_pImpl = NULL;
	}
}

bool CRockusbDevice::OpenPath(const std::wstring &interfacePath)
{
	Close();
	RockusbImpl *impl = new RockusbImpl();
	if (!impl->Open(interfacePath)) {
		delete impl;
		return false;
	}
	m_pImpl = impl;
	return true;
}

bool CRockusbDevice::Read(BYTE *lpBuffer, DWORD dwSize, DWORD dwTimeoutMs)
{
	DWORD actual = ReadSome(lpBuffer, dwSize, dwTimeoutMs);
	return actual == dwSize;
}

DWORD CRockusbDevice::ReadSome(BYTE *lpBuffer, DWORD dwSize, DWORD dwTimeoutMs)
{
	if (!m_pImpl || !lpBuffer || dwSize == 0)
		return 0;
	RockusbImpl *impl = (RockusbImpl *)m_pImpl;
	DWORD packet = impl->inputPacketSize;
	if (packet == 0)
		return 0;

	unsigned long long capacity64 =
		(((unsigned long long)dwSize + packet - 1) / packet) * packet;
	if (capacity64 > 0xFFFFFFFFULL)
		return 0;
	DWORD capacity = (DWORD)capacity64;
	std::vector<BYTE> data(capacity, 0);

	DWORD total = 0;
	ULONGLONG deadline = GetTickCount64() + (ULONGLONG)dwTimeoutMs;
	DWORD offset = 0;
	while (offset < capacity) {
		DWORD chunkLen = capacity - offset;
		if (chunkLen > kMaxBulkTransfer)
			chunkLen = kMaxBulkTransfer;
		DWORD actual = 0;
		for (;;) {
			ULONGLONG now = GetTickCount64();
			if (now >= deadline)
				return 0;
			DWORD remaining = (DWORD)(deadline - now);
			DWORD err = 0;
			bool ok = PerformOverlapped(impl->input, remaining,
				[&](OVERLAPPED *ov, DWORD *n) {
					return ReadFile(impl->input, &data[offset], chunkLen, n, ov);
				}, actual, err);
			if (ok)
				break;
			/* rockusb.sys cancels pending bulk-in after a hardcoded 5s
			 * timer (ERROR_OPERATION_ABORTED); re-arm until deadline. */
			if (err == ERROR_OPERATION_ABORTED)
				continue;
			return 0;
		}
		if (actual > chunkLen)
			return 0;
		total += actual;
		offset += actual;
		if (actual < chunkLen)
			break;
	}
	DWORD copyLen = total < dwSize ? total : dwSize;
	memcpy(lpBuffer, &data[0], copyLen);
	DebugDump("bulk-in", &data[0], total);
	return total;
}

bool CRockusbDevice::Write(const BYTE *lpBuffer, DWORD dwSize, DWORD dwTimeoutMs)
{
	if (dwSize == 0)
		return true;
	if (!m_pImpl || !lpBuffer)
		return false;
	RockusbImpl *impl = (RockusbImpl *)m_pImpl;
	DWORD offset = 0;
	while (offset < dwSize) {
		DWORD chunkLen = dwSize - offset;
		if (chunkLen > kMaxBulkTransfer)
			chunkLen = kMaxBulkTransfer;
		DWORD actual = 0, err = 0;
		bool ok = PerformOverlapped(impl->output, dwTimeoutMs,
			[&](OVERLAPPED *ov, DWORD *n) {
				return WriteFile(impl->output, lpBuffer + offset, chunkLen, n, ov);
			}, actual, err);
		if (!ok || actual != chunkLen)
			return false;
		DebugDump("bulk-out", lpBuffer + offset, chunkLen);
		offset += chunkLen;
	}
	return true;
}

bool CRockusbDevice::ControlDownload(DWORD dwRequest, const BYTE *lpData,
	DWORD dwSize, DWORD dwTimeoutMs)
{
	if (!m_pImpl || !lpData || dwSize > 4096)
		return false;
	RockusbImpl *impl = (RockusbImpl *)m_pImpl;
	DWORD code;
	if (dwRequest == 0x0471)
		code = kDownload471;
	else if (dwRequest == 0x0472)
		code = kDownload472;
	else
		return false;

	DWORD actual = 0, err = 0;
	bool ok = PerformOverlapped(impl->control, dwTimeoutMs,
		[&](OVERLAPPED *ov, DWORD *n) {
			return DeviceIoControl(impl->control, code, (LPVOID)lpData,
				dwSize, NULL, 0, n, ov);
		}, actual, err);
	if (!ok || actual != dwSize)
		return false;
	return true;
}
