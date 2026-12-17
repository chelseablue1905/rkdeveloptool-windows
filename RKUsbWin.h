/*
 * Windows Rockusb driver (rockusb.sys) transport backend.
 *
 * SPDX-License-Identifier:	GPL-2.0+
 */
#ifndef RKUSBWIN_HEADER
#define RKUSBWIN_HEADER
#include "DefineHeader.h"
#include <string>
#include <vector>

struct ROCKUSB_DEVICE_INFO {
	std::wstring interfacePath;
	USHORT usVid;
	USHORT usPid;
	USHORT usbcdUsb;
	UINT uiLocationID;
	int iRefCount;
};

bool RockusbEnumerateDevices(std::vector<ROCKUSB_DEVICE_INFO> &devices);
void RockusbRefDevice(ROCKUSB_DEVICE_INFO *device);
void RockusbUnrefDevice(ROCKUSB_DEVICE_INFO *device);

class CRockusbDevice
{
public:
	CRockusbDevice();
	~CRockusbDevice();

	bool OpenPath(const std::wstring &interfacePath);
	void Close();
	bool Read(BYTE *lpBuffer, DWORD dwSize, DWORD dwTimeoutMs);
	DWORD ReadSome(BYTE *lpBuffer, DWORD dwSize, DWORD dwTimeoutMs);
	bool Write(const BYTE *lpBuffer, DWORD dwSize, DWORD dwTimeoutMs = 5000);
	bool ControlDownload(DWORD dwRequest, const BYTE *lpData, DWORD dwSize, DWORD dwTimeoutMs = 5000);

private:
	void *m_pImpl;
};

#endif
