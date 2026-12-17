#ifndef RKCOMM_HEADER
#define RKCOMM_HEADER
#include "DefineHeader.h"
typedef enum {
		USB_BULK_READ = 0,
		USB_BULK_WRITE,
		USB_CONTROL,
} USB_ACCESS_TYPE;
typedef enum {
	TU_NONE_SUBCODE = 0,
	TU_ERASESYSTEM_SUBCODE = 0xFE,
	TU_LOWERFORMAT_SUBCODE = 0xFD,
	TU_ERASEUSERDATA_SUBCODE = 0xFB,
	TU_GETUSERSECTOR_SUBCODE = 0xF9
} TESTUNIT_SUBCODE;
typedef enum{
	RST_NONE_SUBCODE = 0,
	RST_RESETMSC_SUBCODE,
	RST_POWEROFF_SUBCODE,
	RST_RESETMASKROM_SUBCODE,
	RST_DISCONNECTRESET_SUBCODE
} RESET_SUBCODE;
typedef enum{
	RWMETHOD_IMAGE = 0,
	RWMETHOD_LBA
} RW_SUBCODE;

typedef enum {
		TEST_UNIT_READY = 0,
		READ_FLASH_ID = 0x01,
		TEST_BAD_BLOCK = 0x03,
		READ_SECTOR = 0x04,
		WRITE_SECTOR = 0x05,
		ERASE_NORMAL = 0x06,
		ERASE_FORCE = 0x0B,
		READ_LBA = 0x14,
		WRITE_LBA = 0x15,
		ERASE_SYSTEMDISK = 0x16,
		READ_SDRAM = 0x17,
		WRITE_SDRAM = 0x18,
		EXECUTE_SDRAM = 0x19,
		READ_FLASH_INFO = 0x1A,
		READ_CHIP_INFO = 0x1B,
		SET_RESET_FLAG = 0x1E,
		WRITE_EFUSE = 0x1F,
		READ_EFUSE = 0x20,
		READ_SPI_FLASH = 0x21,
		WRITE_SPI_FLASH = 0x22,
		WRITE_NEW_EFUSE = 0x23,
		READ_NEW_EFUSE = 0x24,
		ERASE_LBA=0x25,
		CHANGE_STORAGE = 0x2A,
		READ_STORAGE = 0x2B,
		READ_CAPABILITY=0xAA,
		TEST_EXTEND = 0x85,
		DEVICE_RESET = 0xFF
} USB_OPERATION_CODE;

#pragma pack(1)

typedef struct {
	BYTE	ucOperCode;
	BYTE	ucReserved;
	DWORD	dwAddress;
	BYTE	ucReserved2;
	USHORT	usLength;
	BYTE	ucReserved3[7];
} CBWCB, *PCBWCB;

typedef struct {
	DWORD	dwCBWSignature;
	DWORD	dwCBWTag;
	DWORD	dwCBWTransferLength;
	BYTE	ucCBWFlags;
	BYTE	ucCBWLUN;
	BYTE	ucCBWCBLength;
	CBWCB	cbwcb;
} CBW, *PCBW;

typedef struct {
	DWORD	dwCSWSignature;
	DWORD	dwCSWTag;
	DWORD	dwCBWDataResidue;
	BYTE	ucCSWStatus;
} CSW, *PCSW;

#pragma pack()

#pragma pack(1)
/*
 * TEST_EXTEND(DIAG) 协议结构，必须与设备端
 * u-boot include/peripherals_test.h 的 test_req_msg_t / test_res_msg_t
 * 逐字节对齐，字段顺序和大小不能改动。
 */
#define DIAG_REQ_MAGIC		0xAA55AA55
#define DIAG_RES_MAGIC		0x55AA55AA
#define CMD_ID_DDR_TEST		0
#define CMD_ID_FLASH_TEST	1

#define DDR_TEST_MASK_DATA_LINES	(1 << 0)
#define DDR_TEST_MASK_ADDR_LINES	(1 << 1)
#define DDR_TEST_MASK_OWN_ADDR		(1 << 2)
#define DDR_TEST_MASK_ALL			(DDR_TEST_MASK_DATA_LINES | \
									 DDR_TEST_MASK_ADDR_LINES | \
									 DDR_TEST_MASK_OWN_ADDR)

typedef enum {
	TEST_RES_PASS = 0,
	TEST_RES_FAIL_UNKNOWN = 1,
	TEST_RES_FAIL_INVALID_PARAM = 2,
	TEST_RES_FAIL_DDR_ERROR = 3,
	TEST_RES_FAIL_FLASH_ERROR = 4,
} TEST_STATUS_E;

typedef struct {
	UINT	uiMagic;		/* DIAG_REQ_MAGIC */
	UINT	uiCmdId;		/* CMD_ID_DDR_TEST / CMD_ID_FLASH_TEST */
	UINT	uiTimeoutMs;
	UINT	uiVersion;
	union {
		struct {
			unsigned long long ullBaseAddr;
			unsigned long long ullTestSize;
			UINT	uiTestItemMask;
			UINT	uiLoopCount;
			BYTE	ucReserved[16];
		} ddr;
		struct {
			unsigned long long ullBenchLbaAddr;
			UINT	uiBenchSizeKb;
			UINT	uiFlashType;
			UINT	uiPhysicalPartitionNumber;
			UINT	uiTestItemMask;
			BYTE	ucReserved[16];
		} flash;
	} param;
	UINT	uiReserved;
	UINT	uiChecksum;		/* 逐字节累加，不含本字段 */
} TEST_REQ_MSG, *PTEST_REQ_MSG;

typedef struct {
	UINT	uiMagic;		/* DIAG_RES_MAGIC */
	UINT	uiCmdId;
	UINT	uiStatus;		/* TEST_STATUS_E */
	UINT	uiVersion;
	union {
		struct {
			unsigned long long ullFailedAddr;
			unsigned long long ullExpectedData;
			unsigned long long ullActualData;
			UINT	uiFailedMask;
			BYTE	ucReserved[12];
		} ddr;
		struct {
			BYTE	ucPreEolInfo;		/* Ext_CSD Byte 267 */
			BYTE	ucLifeTypA;		/* Ext_CSD Byte 268 */
			BYTE	ucLifeTypB;		/* Ext_CSD Byte 269 */
			BYTE	ucRpmbProvisioned;	/* 1: RPMB 已写 Key */
			UINT	uiMdYear;
			UINT	uiRwSpeedMbps;
			UINT	uiNewBadBlocks;
			UINT	uiFailedMask;
			BYTE	ucReserved[20];
		} flash;
	} result;
	UINT	uiReserved;
	UINT	uiChecksum;
} TEST_RES_MSG, *PTEST_RES_MSG;
#pragma pack()

/* 结构体长度必须与设备端 peripherals_test.h 一致（各 64 字节），
 * 编译期强制检查，防止字段改动导致两边不对齐 */
typedef char _test_req_size_check[(sizeof(TEST_REQ_MSG) == 64) ? 1 : -1];
typedef char _test_res_size_check[(sizeof(TEST_RES_MSG) == 64) ? 1 : -1];

#define CMD_TIMEOUT 0
#define CBW_SIGN			0x43425355	/* "USBC" */
#define CSW_SIGN			0x53425355	/* "USBS" */

#define DIRECTION_OUT		0x00
#define DIRECTION_IN		0x80
#define MAX_TEST_BLOCKS		512
#define MAX_ERASE_BLOCKS	16
#define  MAX_CLEAR_LEN	16*1024

#ifndef ERR_SUCCESS
#define ERR_SUCCESS		0
#endif
#define ERR_DEVICE_READY		0
#define ERR_DEVICE_OPEN_FAILED	-1
#define ERR_CSW_OPEN_FAILED		-2
#define ERR_DEVICE_WRITE_FAILED	-3
#define ERR_DEVICE_READ_FAILED	-4
#define ERR_CMD_NOTMATCH		-5
#define ERR_DEVICE_UNREADY		-6
#define ERR_FOUND_BAD_BLOCK		-7
#define ERR_FAILED				-8
#define ERR_CROSS_BORDER		-9
#define ERR_DEVICE_NOT_SUPPORT  -10
#define ERR_REQUEST_NOT_SUPPORT  -11
#define ERR_REQUEST_FAIL		-12
#define ERR_BUFFER_NOT_ENOUGH   -13
#define UFI_CHECK_SIGN(cbw, csw) ((CSW_SIGN == (csw).dwCSWSignature) && ((csw).dwCSWTag == (cbw).dwCBWTag))

class CRKLog;
class CRockusbDevice;
class CRKComm
{
public:
	virtual int RKU_EraseBlock(BYTE ucFlashCS, DWORD dwPos, DWORD dwCount, BYTE ucEraseType) = 0;
	virtual int RKU_ReadChipInfo(BYTE *lpBuffer) = 0;
	virtual int RKU_ReadFlashID(BYTE *lpBuffer) = 0;
	virtual int RKU_ReadCapability(BYTE *lpBuffer)=0;
	virtual int RKU_ReadFlashInfo(BYTE *lpBuffer, UINT *puiRead = NULL) = 0;
	virtual int RKU_ReadLBA(DWORD dwPos, DWORD dwCount, BYTE *lpBuffer, BYTE bySubCode = RWMETHOD_IMAGE) = 0;	
	virtual int RKU_ResetDevice(BYTE bySubCode = RST_NONE_SUBCODE) = 0;
	virtual int RKU_TestDeviceReady(DWORD *dwTotal = NULL, DWORD *dwCurrent = NULL, BYTE bySubCode = TU_NONE_SUBCODE) = 0;
	virtual int RKU_WriteLBA(DWORD dwPos, DWORD dwCount, BYTE *lpBuffer, BYTE bySubCode = RWMETHOD_IMAGE) = 0;
	virtual int RKU_WriteSector(DWORD dwPos, DWORD dwCount, BYTE *lpBuffer) = 0;
    virtual int RKU_DeviceRequest(DWORD dwRequest, BYTE *lpBuffer, DWORD dwDataSize) = 0;
	virtual int RKU_TestExtend(BYTE *lpReq, UINT uiReqSize, BYTE *lpRes, UINT uiResSize) = 0;
	virtual bool Reset_Usb_Config(STRUCT_RKDEVICE_DESC devDesc) = 0;
	virtual bool Reset_Usb_Device() = 0;
	virtual int RKU_EraseLBA(DWORD dwPos,DWORD dwCount)=0;
	CRKComm(CRKLog *pLog);
	virtual ~CRKComm();
protected:
	STRUCT_RKDEVICE_DESC m_deviceDesc;
	CRKLog *m_log;
private:
	virtual bool RKU_Write(BYTE *lpBuffer, DWORD dwSize) = 0;
	virtual bool RKU_Read(BYTE *lpBuffer, DWORD dwSize) = 0;
};
class CRKUsbComm:public CRKComm
{
public:
	virtual	int RKU_EraseBlock(BYTE ucFlashCS, DWORD dwPos, DWORD dwCount, BYTE ucEraseType);
	virtual int RKU_ChangeStorage(BYTE storage);
	virtual int RKU_ReadStorage(BYTE *storage);
	virtual int RKU_ReadChipInfo(BYTE *lpBuffer);
	virtual int RKU_ReadFlashID(BYTE *lpBuffer);
	virtual int RKU_ReadCapability(BYTE *lpBuffer);
	virtual int RKU_ReadFlashInfo(BYTE *lpBuffer, UINT *puiRead = NULL);
	virtual int RKU_ReadLBA(DWORD dwPos, DWORD dwCount, BYTE *lpBuffer, BYTE bySubCode = RWMETHOD_IMAGE);
	virtual int RKU_ResetDevice(BYTE bySubCode = RST_NONE_SUBCODE);
	virtual int RKU_TestDeviceReady(DWORD *dwTotal = NULL, DWORD *dwCurrent = NULL, BYTE bySubCode = TU_NONE_SUBCODE);
	virtual int RKU_WriteLBA(DWORD dwPos, DWORD dwCount, BYTE *lpBuffer, BYTE bySubCode = RWMETHOD_IMAGE);
	virtual int RKU_WriteSector(DWORD dwPos, DWORD dwCount, BYTE *lpBuffer);
    virtual int RKU_DeviceRequest(DWORD dwRequest, BYTE *lpBuffer, DWORD dwDataSize);
	virtual int RKU_TestExtend(BYTE *lpReq, UINT uiReqSize, BYTE *lpRes, UINT uiResSize);
	CRKUsbComm(STRUCT_RKDEVICE_DESC devDesc, CRKLog *pLog, bool &bRet);
	virtual ~CRKUsbComm();
    virtual bool Reset_Usb_Config(STRUCT_RKDEVICE_DESC devDesc);
	virtual bool Reset_Usb_Device();
	virtual int RKU_EraseLBA(DWORD dwPos,DWORD dwCount);
private:
	CRockusbDevice *m_pRockusb;
	DWORD m_readTimeoutMs;
	virtual bool RKU_Write(BYTE *lpBuffer, DWORD dwSize);
	virtual bool RKU_Read(BYTE *lpBuffer, DWORD dwSize);
	bool InitializeUsb(STRUCT_RKDEVICE_DESC devDesc);
	bool InitializeRockusb(STRUCT_RKDEVICE_DESC devDesc);
	void UninitializeUsb();
	bool RKU_ClearBuffer(CBW &cbw, CSW &csw);
	DWORD RKU_Read_EX(BYTE *lpBuffer, DWORD dwSize);
	void InitializeCBW(PCBW pCBW, USB_OPERATION_CODE code);
	int RandomInteger(int low, int high);
	DWORD MakeCBWTag();
};

#endif