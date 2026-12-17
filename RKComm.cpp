/*
 * (C) Copyright 2017 Fuzhou Rockchip Electronics Co., Ltd
 * Seth Liu 2017.03.01
 *
 * SPDX-License-Identifier:	GPL-2.0+
 */

#include "RKComm.h"
#include "RKLog.h"
#include "RKUsbWin.h"
#include "Endian.h"
extern unsigned short CRC_CCITT(unsigned char* p, UINT CalculateNumber);
CRKComm::CRKComm(CRKLog *pLog)
{
	memset(&m_deviceDesc,0,sizeof(STRUCT_RKDEVICE_DESC));
	m_log = pLog;
}
CRKComm::~CRKComm()
{
}

CRKUsbComm::CRKUsbComm(STRUCT_RKDEVICE_DESC devDesc, CRKLog *pLog, bool &bRet):CRKComm(pLog)
{
	bRet = InitializeUsb(devDesc);
}
CRKUsbComm::~CRKUsbComm()
{
	UninitializeUsb();
}

bool CRKUsbComm::InitializeUsb(STRUCT_RKDEVICE_DESC devDesc)
{
	m_pRockusb = NULL;
	m_readTimeoutMs = 5000;
	if (!devDesc.pUsbHandle) {
		return false;
	}
	memcpy(&m_deviceDesc, &devDesc, sizeof(STRUCT_RKDEVICE_DESC));

	if (InitializeRockusb(devDesc))
		return true;

	if (m_log) {
		m_log->Record("Error:InitializeUsb-->open device failed (Rockusb)");
	}
	return false;
}

bool CRKUsbComm::InitializeRockusb(STRUCT_RKDEVICE_DESC devDesc)
{
	ROCKUSB_DEVICE_INFO *pInfo = (ROCKUSB_DEVICE_INFO *)devDesc.pUsbHandle;
	if (!pInfo)
		return false;
	CRockusbDevice *pDev = new CRockusbDevice();
	if (!pDev->OpenPath(pInfo->interfacePath)) {
		delete pDev;
		return false;
	}
	m_pRockusb = pDev;
	return true;
}

void CRKUsbComm::UninitializeUsb()
{
	if (m_pRockusb) {
		delete m_pRockusb;
		m_pRockusb = NULL;
	}
	memset(&m_deviceDesc, 0, sizeof(STRUCT_RKDEVICE_DESC));
	m_readTimeoutMs = 5000;
	return ;
}
bool CRKUsbComm::Reset_Usb_Config(STRUCT_RKDEVICE_DESC devDesc)
{
    bool bRet;
    UninitializeUsb();
    bRet = InitializeUsb(devDesc);
    return bRet;
}
bool CRKUsbComm::Reset_Usb_Device()
{
	return m_pRockusb != NULL;
}

bool CRKUsbComm::RKU_Read(BYTE* lpBuffer, DWORD dwSize)
{
	if (!m_pRockusb)
		return false;
	if (!m_pRockusb->Read(lpBuffer, dwSize, m_readTimeoutMs)) {
		if (m_log) {
			m_log->Record("Error:RKU_Read failed (Rockusb), size=%d", dwSize);
		}
		return false;
	}
	return true;
}

bool CRKUsbComm::RKU_Write(BYTE* lpBuffer, DWORD dwSize)
{
	if (!m_pRockusb)
		return false;
	if (!m_pRockusb->Write(lpBuffer, dwSize, 5000)) {
		if (m_log) {
			m_log->Record("Error:RKU_Write failed (Rockusb), size=%d", dwSize);
		}
		return false;
	}
	return true;
}
int CRKUsbComm::RandomInteger(int low, int high)
{
	int k;
	double d;

	d = (double)rand() / ((double)RAND_MAX + 1);
	k = (int)(d * (high - low + 1));
	return (low + k);
}
DWORD CRKUsbComm::MakeCBWTag()
{
	DWORD tag = 0;
	int i = 0;

	for(i=0; i<4; i++){
		tag <<= 8;
		tag += RandomInteger(0, 0xFF);
	}
	return tag;
}
void CRKUsbComm::InitializeCBW(PCBW pCBW, USB_OPERATION_CODE code)
{
	memset(pCBW,0, sizeof(CBW));

	pCBW->dwCBWSignature = CBW_SIGN;
	pCBW->dwCBWTag = MakeCBWTag();
	pCBW->cbwcb.ucOperCode = code;

	switch(code) {
		case TEST_UNIT_READY:	/* Test Unit Ready	: 0 */
		case READ_FLASH_ID:		/* Read Flash ID	: 1 */
		case READ_FLASH_INFO:
		case READ_CHIP_INFO:
		case READ_EFUSE:
		case READ_CAPABILITY:
		case READ_STORAGE:
			pCBW->ucCBWFlags= DIRECTION_IN;
			pCBW->ucCBWCBLength = 0x06;
			break;
		case DEVICE_RESET:		/* Reset Device		: 0xff */
		case TEST_EXTEND:		/* Test Extend(DIAG)	: 0x85 */
		case ERASE_SYSTEMDISK:
		case SET_RESET_FLAG:
		case CHANGE_STORAGE:
			pCBW->ucCBWFlags = DIRECTION_OUT;
			pCBW->ucCBWCBLength = 0x06;
			break;
		case TEST_BAD_BLOCK:	/* Test Bad Block	: 3 */
		case READ_SECTOR:		/* Read Pages		: 4 */
		case READ_LBA:		/* Read Pages		: 4 */
		case READ_SDRAM:		/* Write Pages		: 15 */
		case READ_SPI_FLASH:
		case READ_NEW_EFUSE:
			pCBW->ucCBWFlags = DIRECTION_IN;
			pCBW->ucCBWCBLength = 0x0a;
			break;
		case WRITE_SECTOR:		/* Write Pages		: 5 */
		case WRITE_LBA:		/* Write Pages		: 15 */
		case WRITE_SDRAM:		/* Write Pages		: 15 */
		case EXECUTE_SDRAM:
		case ERASE_NORMAL:		/* Erase Blocks		: 6 */
		case ERASE_FORCE:		/* Read Spare		: 11 */
		case WRITE_EFUSE:
		case WRITE_SPI_FLASH:
		case WRITE_NEW_EFUSE:
		case ERASE_LBA:
			pCBW->ucCBWFlags = DIRECTION_OUT;
			pCBW->ucCBWCBLength = 0x0a;
			break;
		default:
			break;
	}
}


bool CRKUsbComm::RKU_ClearBuffer(CBW& cbw, CSW& csw)
{
	DWORD dwReadBytes=0;
	DWORD dwTotalRead=0;
	int iTryCount;
	iTryCount = 3;
	do {
		dwReadBytes = RKU_Read_EX((BYTE*)&csw, sizeof(CSW) );

		if (UFI_CHECK_SIGN(cbw,csw))
		{
			return true;
		}
		if (dwReadBytes != sizeof(CSW))
		{
			iTryCount--;
			sleep(3);
		}
		dwTotalRead += dwReadBytes;
		if (dwTotalRead >= MAX_CLEAR_LEN)
		{
			break;
		}
	}while ( iTryCount > 0 );
	return false;
}

DWORD CRKUsbComm::RKU_Read_EX(BYTE* lpBuffer, DWORD dwSize)
{
	if (!m_pRockusb)
		return 0;
	DWORD dwRead = m_pRockusb->ReadSome(lpBuffer, dwSize, 5000);
	if (dwRead == 0 && m_log) {
		m_log->Record("Error:RKU_Read_EX failed (Rockusb), size=%d", dwSize);
	}
	return dwRead;
}

int CRKUsbComm::RKU_EraseBlock(BYTE ucFlashCS, DWORD dwPos, DWORD dwCount, BYTE ucEraseType)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_EraseBlock failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }
	CBW cbw;
	CSW csw;
	USHORT usCount;
	usCount = dwCount;
	if(dwCount > MAX_ERASE_BLOCKS)
		return ERR_CROSS_BORDER;

	InitializeCBW(&cbw, (USB_OPERATION_CODE)ucEraseType);
	cbw.ucCBWLUN = ucFlashCS;
	cbw.cbwcb.dwAddress = EndianU32_LtoB(dwPos);
	cbw.cbwcb.usLength = EndianU16_LtoB(usCount);

	if(!RKU_Write((BYTE *)&cbw, sizeof(CBW)))
	{
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read((BYTE *)&csw, sizeof(CSW)))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	if(csw.ucCSWStatus == 1)
		return ERR_FOUND_BAD_BLOCK;

	return ERR_SUCCESS;
}
int CRKUsbComm::RKU_ReadChipInfo(BYTE* lpBuffer)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_ReadChipInfo failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }

	CBW cbw;
	CSW csw;

	InitializeCBW(&cbw, READ_CHIP_INFO);
	cbw.dwCBWTransferLength = 16;

	if(!RKU_Write((BYTE *)&cbw, sizeof(CBW)))
	{
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read(lpBuffer, 16))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if(!RKU_Read( (BYTE *)&csw, sizeof(CSW)))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	return ERR_SUCCESS;
}
int CRKUsbComm::RKU_ReadFlashID(BYTE* lpBuffer)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_ReadChipInfo failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }

	CBW cbw;
	CSW csw;

	InitializeCBW(&cbw, READ_FLASH_ID);
	cbw.dwCBWTransferLength = 5;

	if(!RKU_Write((BYTE *)&cbw, sizeof(CBW)))
	{
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read(lpBuffer, 5))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if(!RKU_Read( (BYTE *)&csw, sizeof(CSW)))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	return ERR_SUCCESS;
}
int CRKUsbComm::RKU_ReadFlashInfo(BYTE* lpBuffer, UINT *puiRead)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_ReadFlashInfo failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }
	CBW cbw;
	CSW csw;

	InitializeCBW(&cbw, READ_FLASH_INFO);
	cbw.dwCBWTransferLength = 11;

	if(!RKU_Write((BYTE *)&cbw, sizeof(CBW)))
	{
		return ERR_DEVICE_WRITE_FAILED;
	}

	DWORD dwRead;
	dwRead = RKU_Read_EX(lpBuffer, 512);
	if ((dwRead < 11) || (dwRead > 512))
	{
		return ERR_DEVICE_READ_FAILED;
	}
	if (puiRead)
	{
		*puiRead = dwRead;
	}
/*
	if(!RKU_Read(hDev, lpBuffer, 11))
	{
		return ERR_DEVICE_READ_FAILED;
	}
*/
	if(!RKU_Read((BYTE *)&csw, sizeof(CSW)))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	return ERR_SUCCESS;
}
int CRKUsbComm::RKU_ReadCapability(BYTE* lpBuffer)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_ReadCapability failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }
    
	CBW cbw;
	CSW csw;
	DWORD dwRead;
	
	InitializeCBW(&cbw, READ_CAPABILITY);
	cbw.dwCBWTransferLength = 8;
	
	if(!RKU_Write((BYTE*)&cbw, sizeof(CBW)))
	{
		return ERR_DEVICE_WRITE_FAILED;	
	}

	dwRead = RKU_Read_EX((BYTE*)&csw, sizeof(CSW));
		
	if(dwRead != 8)
	{	
		return ERR_DEVICE_READ_FAILED;		
	}
	memcpy(lpBuffer, (BYTE*)&csw, 8);
	
	if(!RKU_Read((BYTE*)&csw, sizeof(CSW)))
	{	
		return ERR_DEVICE_READ_FAILED;		
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;			
	
	return ERR_SUCCESS;			
}

int CRKUsbComm::RKU_ReadLBA(DWORD dwPos, DWORD dwCount, BYTE* lpBuffer, BYTE bySubCode)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_ReadLBA failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }
	CBW cbw;
	CSW csw;
	USHORT wSectorSize;
	USHORT usSectorLen;
	wSectorSize = 512;
	usSectorLen=dwCount;

	InitializeCBW(&cbw, READ_LBA);
	cbw.dwCBWTransferLength = dwCount * wSectorSize;
	cbw.cbwcb.dwAddress = EndianU32_LtoB(dwPos);
	cbw.cbwcb.usLength = EndianU16_LtoB(usSectorLen);
	cbw.cbwcb.ucReserved = bySubCode;

	if(!RKU_Write((BYTE *)&cbw, sizeof(CBW)))
	{
		return ERR_DEVICE_WRITE_FAILED;
	}
	DWORD dwTotal;
	dwTotal = usSectorLen * wSectorSize;

	if(!RKU_Read(lpBuffer, dwTotal))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if(!RKU_Read((BYTE*)&csw, sizeof(CSW)))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	if(csw.ucCSWStatus == 1)
		return ERR_FAILED;

	return ERR_SUCCESS;
}

int CRKUsbComm::RKU_ResetDevice(BYTE bySubCode)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_ResetDevice failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }

	CBW cbw;
	CSW csw;

	InitializeCBW(&cbw, DEVICE_RESET);
	cbw.cbwcb.ucReserved = bySubCode;

	if(!RKU_Write((BYTE *)&cbw, sizeof(CBW)))
	{
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read((BYTE *)&csw, sizeof(CSW)))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) ) {
		bool bRet;
		bRet = RKU_ClearBuffer(cbw, csw);
		if (!bRet) {
			return ERR_CMD_NOTMATCH;
		}
	}

	if(csw.ucCSWStatus == 1)
		return ERR_FAILED;

	return ERR_SUCCESS;
}

int CRKUsbComm::RKU_ChangeStorage(BYTE storage)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_ChangeStorage failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }

	CBW cbw;
	CSW csw;

	InitializeCBW(&cbw, CHANGE_STORAGE);
	cbw.cbwcb.ucReserved = storage;

	if(!RKU_Write((BYTE *)&cbw, sizeof(CBW)))
	{
		printf("AMO: ERR_DEVICE_WRITE_FAILED\n");
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read((BYTE *)&csw, sizeof(CSW)))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) ) {
		bool bRet;
		bRet = RKU_ClearBuffer(cbw, csw);
		if (!bRet) {
			return ERR_CMD_NOTMATCH;
		}
	}

	if(csw.ucCSWStatus == 1)
		return ERR_FAILED;

	return ERR_SUCCESS;
}

int CRKUsbComm::RKU_ReadStorage(BYTE* storage)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_ReadCapability failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }

	CBW cbw;
	CSW csw;
	DWORD dwRead;

	InitializeCBW(&cbw, READ_STORAGE);
	cbw.dwCBWTransferLength = 4;

	if(!RKU_Write((BYTE*)&cbw, sizeof(CBW)))
	{
		return ERR_DEVICE_WRITE_FAILED;
	}

	DWORD storage_bits;
	dwRead = RKU_Read_EX((BYTE*)&storage_bits, sizeof(storage_bits));

	if(dwRead != 4)
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if(!RKU_Read((BYTE*)&csw, sizeof(CSW)))
	{
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	/* search the bit index */
	*storage = 255;
	for (unsigned i=0; i < 32; i++) {
		if (storage_bits & (1<<i)) {
			*storage = i;
			break;
		}
	}
	return ERR_SUCCESS;
}


int CRKUsbComm::RKU_TestDeviceReady(DWORD *dwTotal, DWORD *dwCurrent, BYTE bySubCode)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_TestDeviceReady failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }
	CBW cbw;
	CSW csw;

	InitializeCBW(&cbw, TEST_UNIT_READY);

	cbw.cbwcb.ucReserved = bySubCode;
	if(!RKU_Write( (BYTE *)&cbw, sizeof(CBW))) {
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read( (BYTE *)&csw, sizeof(CSW))) {
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) ) {
		bool bRet;
		bRet = RKU_ClearBuffer(cbw ,csw);
		if (!bRet) {
			return ERR_CMD_NOTMATCH;
		}
	}

	if ((dwTotal!=NULL)&&(dwCurrent!=NULL)) {
		*dwCurrent = (csw.dwCBWDataResidue >>16);
		*dwTotal = (csw.dwCBWDataResidue & 0x0000FFFF);

		*dwTotal = EndianU16_BtoL(*dwTotal);
		*dwCurrent = EndianU16_BtoL(*dwCurrent);
	}
	if(csw.ucCSWStatus == 1) {
		return ERR_DEVICE_UNREADY;
	}

	return ERR_DEVICE_READY;
}
int CRKUsbComm::RKU_WriteLBA(DWORD dwPos, DWORD dwCount, BYTE* lpBuffer, BYTE bySubCode)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_WriteLBA failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }
	CBW cbw;
	CSW csw;
	USHORT wSectorSize;
	USHORT usCount;
	wSectorSize = 512;
	usCount = dwCount;
	DWORD dwTotal = usCount * wSectorSize;

	InitializeCBW(&cbw, WRITE_LBA);
	cbw.dwCBWTransferLength = dwCount * wSectorSize;
	cbw.cbwcb.dwAddress = EndianU32_LtoB(dwPos);
	cbw.cbwcb.usLength = EndianU16_LtoB(usCount);
	cbw.cbwcb.ucReserved = bySubCode;
	if(!RKU_Write( (BYTE *)&cbw, sizeof(CBW))) {
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Write( lpBuffer, dwTotal)) {
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read( (BYTE *)&csw, sizeof(CSW))) {
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	if(csw.ucCSWStatus == 1)
		return ERR_FAILED;

	return ERR_SUCCESS;
}
int CRKUsbComm::RKU_EraseLBA(DWORD dwPos, DWORD dwCount)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_WriteLBA failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }
	CBW cbw;
	CSW csw;
	USHORT usCount;
	usCount = dwCount;


	InitializeCBW(&cbw, ERASE_LBA);
	cbw.cbwcb.dwAddress = EndianU32_LtoB(dwPos);
	cbw.cbwcb.usLength = EndianU16_LtoB(usCount);

	if(!RKU_Write( (BYTE *)&cbw, sizeof(CBW))) {
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read( (BYTE *)&csw, sizeof(CSW))) {
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	if(csw.ucCSWStatus == 1)
		return ERR_FAILED;

	return ERR_SUCCESS;
}

int CRKUsbComm::RKU_WriteSector(DWORD dwPos, DWORD dwCount, BYTE *lpBuffer)
{
    if ((m_deviceDesc.emUsbType != RKUSB_LOADER) && (m_deviceDesc.emUsbType != RKUSB_MASKROM)) {
        if (m_log) {
            m_log->Record("Error:RKU_WriteSector failed,device not support");
        }
        return ERR_DEVICE_NOT_SUPPORT;
    }
	CBW cbw;
	CSW csw;
	USHORT wSectorSize;
	USHORT usCount;
	usCount=dwCount;
	if(usCount > 32)
		return ERR_CROSS_BORDER;

	wSectorSize = 528;
	InitializeCBW(&cbw, WRITE_SECTOR);
	cbw.dwCBWTransferLength = dwCount * wSectorSize;
	cbw.cbwcb.dwAddress = EndianU32_LtoB(dwPos);
	cbw.cbwcb.usLength = EndianU16_LtoB(usCount);

	if(!RKU_Write( (BYTE *)&cbw, sizeof(CBW))) {
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Write( lpBuffer, usCount * wSectorSize)) {
		return ERR_DEVICE_WRITE_FAILED;
	}

	if(!RKU_Read( (BYTE *)&csw, sizeof(CSW))) {
		return ERR_DEVICE_READ_FAILED;
	}

	if( !UFI_CHECK_SIGN(cbw, csw) )
		return ERR_CMD_NOTMATCH;

	if(csw.ucCSWStatus == 1)
		return ERR_FAILED;

	return ERR_SUCCESS;
}


int CRKUsbComm::RKU_TestExtend(BYTE *lpReq, UINT uiReqSize, BYTE *lpRes, UINT uiResSize)
{
	if (lpReq == NULL || lpRes == NULL ||
	    uiReqSize != sizeof(TEST_REQ_MSG) || uiResSize != sizeof(TEST_RES_MSG)) {
		if (m_log) {
			m_log->Record("Error:RKU_TestExtend failed, invalid args");
		}
		return ERR_REQUEST_NOT_SUPPORT;
	}

	CBW cbw;
	CSW csw;
	memset(&cbw, 0, sizeof(CBW));
	memset(&csw, 0, sizeof(CSW));

	InitializeCBW(&cbw, TEST_EXTEND);
	cbw.dwCBWTransferLength = uiReqSize;

	/* CBW(OUT) + req_msg + res_msg(IN) + CSW
	 * 设备端同步执行 memtest，可能耗时数分钟 */
	if (!RKU_Write((BYTE *)&cbw, sizeof(CBW))) {
		if (m_log) {
			m_log->Record("Error:RKU_TestExtend failed, send CBW failed");
		}
		return ERR_DEVICE_WRITE_FAILED;
	}
	if (!RKU_Write(lpReq, uiReqSize)) {
		if (m_log) {
			m_log->Record("Error:RKU_TestExtend failed, send req_msg failed");
		}
		return ERR_DEVICE_WRITE_FAILED;
	}
	/* The device runs memtest synchronously; allow tens of minutes under
	 * rockusb.sys (the driver cancels and retries every 5 seconds). */
	DWORD savedReadTimeout = m_readTimeoutMs;
	if (m_pRockusb)
		m_readTimeoutMs = 30 * 60 * 1000;
	bool bReadRes = RKU_Read(lpRes, uiResSize);
	m_readTimeoutMs = savedReadTimeout;
	if (!bReadRes) {
		if (m_log) {
			m_log->Record("Error:RKU_TestExtend failed, read res_msg failed");
		}
		return ERR_DEVICE_READ_FAILED;
	}
	if (!RKU_Read((BYTE *)&csw, sizeof(CSW))) {
		if (m_log) {
			m_log->Record("Error:RKU_TestExtend failed, read CSW failed");
		}
		return ERR_CSW_OPEN_FAILED;
	}
	if (!UFI_CHECK_SIGN(cbw, csw)) {
		if (m_log) {
			m_log->Record("Error:RKU_TestExtend failed, CSW not match");
		}
		return ERR_CMD_NOTMATCH;
	}
	if (csw.ucCSWStatus == 1) {
		if (m_log) {
			m_log->Record("Error:RKU_TestExtend failed, CSW status fail");
		}
		return ERR_REQUEST_FAIL;
	}
	return ERR_SUCCESS;
}

int CRKUsbComm::RKU_DeviceRequest(DWORD dwRequest, BYTE *lpBuffer, DWORD dwDataSize)
{
	if (m_deviceDesc.emUsbType != RKUSB_MASKROM) {
	    if (m_log) {
	        m_log->Record("Error:RKU_DeviceRequest failed,device not support");
	    }
	    return ERR_DEVICE_NOT_SUPPORT;
	}
	if ((dwRequest != 0x0471) && (dwRequest != 0x0472)) {
		if (m_log) {
	        m_log->Record("Error:RKU_DeviceRequest failed,request not support");
	    }
	    return ERR_REQUEST_NOT_SUPPORT;
	}

	bool bSendPendPacket = false;
	USHORT crcValue = 0xffff;
	BYTE *pData = NULL;
	pData = new BYTE[dwDataSize + 5];
	memset(pData, 0, dwDataSize + 5);
	memcpy(pData, lpBuffer, dwDataSize);

	switch(dwDataSize % 4096) {
		case 4095:
			++dwDataSize;
			break;
		case 4094:
			bSendPendPacket = true;
			break;
		case 0:
		default:
			break;
	}

	crcValue = CRC_CCITT(pData, dwDataSize);
	pData[dwDataSize] = (crcValue & 0xff00) >> 8;
	pData[dwDataSize+1] = crcValue & 0x00ff;
	dwDataSize += 2;

	UINT nSendBytes = 0;
	DWORD dwTotalSended = 0;

	while(dwTotalSended < dwDataSize) {
		nSendBytes = ( (dwDataSize - dwTotalSended) > 4096) ? 4096 : (dwDataSize - dwTotalSended);
		if (!m_pRockusb ||
				!m_pRockusb->ControlDownload(dwRequest, pData + dwTotalSended, nSendBytes, 5000)) {
			if (m_log) {
				m_log->Record("Error:RKU_DeviceRequest-->DeviceRequest vendor=0x%x failed (Rockusb)", dwRequest);
			}
			delete []pData;
			return ERR_REQUEST_FAIL;
		}
		dwTotalSended += nSendBytes;
	}

	if(bSendPendPacket) {
		BYTE ucFillByte = 0;
		if (!m_pRockusb ||
				!m_pRockusb->ControlDownload(dwRequest, &ucFillByte, 1, 5000)) {
			if (m_log) {
				m_log->Record("Error:RKU_DeviceRequest-->DeviceRequest vendor=0x%x failed (Rockusb)", dwRequest);
			}
			delete []pData;
			return ERR_REQUEST_FAIL;
		}
	}

	delete []pData;

    return ERR_SUCCESS;
}


