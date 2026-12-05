# Quectel EC2x/EG2x/EG9x/EM05 AIDL radio HAL

A vendor radio HAL for AOSP 17 (Baklava) that implements the **current AIDL
radio interfaces (version 5)** and drives Quectel LTE modules such as EC20
over AT commands.

It provides:

* mobile data (ECM/RNDIS USB network interface, DHCP, APN/PDP activation),
* circuit-switched voice calls (dial/answer/hangup/DTMF/SS/USSD),
* SMS (PDU mode send/receive/status reports, SIM storage),
* SIM/UICC access (`AT+CRSM`, `AT+CSIM`, `AT+CCHO/AT+CGLA`),
* network registration, signal strength, operator selection and cell info,
* modem identity, radio power and radio capability,
* SIM slot status and phone capability.

IMS is provided by the AOSP 17 `ImsStack` package (SIP/RTP, registration,
MMTEL, SMS, config and media); the radio HAL itself remains an AT/CSFB voice
path.  The device overlays select `com.android.imsstack` as the MMTEL/RCS
implementation and enable the CMCC VoLTE carrier flags.  SAP is not
implemented.

## Contents

```
Android.bp
config/radio-ril-quectel.conf          runtime configuration
product/radio-ril-quectel.mk           product integration
rc/android.hardware.radio.quectel.rc   init service
vintf/android.hardware.radio.quectel.xml
sepolicy/                              file contexts + domain rules
src/
  main.cpp                             registers the seven AIDL services
  at/AtChannel.{h,cpp}                 serial port, command/URC engine
  common/Config.{h,cpp}                /vendor/etc/radio-ril-quectel.conf
  common/Executor.{h,cpp}              single-threaded AT worker
  hal/RadioContext.{h,cpp}             backend owner + URC fan-out
  hal/RadioHals.h                      HAL class declarations
  hal/Radio{Modem,Network,Sim,Voice,Data,Messaging,Config}.cpp
  hal/generated/                       generated unsupported-request bases
  modem/ModemBackend.h                 vendor-neutral backend interface
  modem/ModemTypes.h                   vendor-neutral data model
  modem/quectel/QuectelBackend.{h,cpp} AT implementation
  modem/quectel/DataConnection.{h,cpp} ECM/RNDIS + DHCP
tools/gen_hal_defaults.py              regenerates hal/generated
```

The generated bases exist because every AIDL method is pure virtual.  They
answer every unimplemented request with
`RadioError::REQUEST_NOT_SUPPORTED` through the correct response callback;
the handwritten classes override the requests this HAL supports.

## Layering

```mermaid
flowchart TD
  TM[Telephony / RIL Java] -->|AIDL v5| H[HAL: RadioModem/Network/Sim/Voice/Data/Messaging/Config]
  H -->|typed calls, serialized| C[RadioContext + Executor]
  C --> B[ModemBackend]
  B --> Q[QuectelBackend]
  Q --> A[AtChannel: /dev/ttyUSB2]
  Q --> D[DataConnection: ECM/RNDIS + DHCP]
  A -->|URCs| C
```

`RadioHals` knows nothing about AT syntax.  `ModemBackend` is the only
interface a new module family has to implement; see
[Adding another module](#adding-another-module).

## Document analysis

| Document | Relevant finding | Use in this HAL |
| --- | --- | --- |
| `Quectel_EC20-CN_硬件设计手册_V1.0` | VBAT 3.3–4.3 V (typ. 3.8 V), USB 2.0 480 Mbps, (U)SIM 1.8/3.0 V with `USIM_PRESENCE`, PCM 16-bit linear for audio, SMS text/PDU, LTE Cat 4 | Board wiring notes below; PDU SMS mode; voice audio is a board/audio-HAL responsibility |
| `EC2xEG2xEG9xEM05系列_USB描述符介绍_V1.2` | Interfaces: 0 diagnostic, 1 NMEA, 2 AT, 3 modem/PPP, 4 USB network, 5 ADB; 6–8 optional audio. Network driver supports ECM/RNDIS/NDIS/MBIM | AT port default `/dev/ttyUSB2`; data over interface 4 (`usb0`/`rndis0`) |
| `EC2xEG2xEG9xEM05系列_PPP_应用指导_V1.2` | APN via `AT+CGDCONT`, dial `ATD*99#`; data/command mode switching with DTR or `+++` | Documented PPP alternative; the default path is ECM because AOSP 17 has no `external/ppp` |
| `EC2xEG2xEG9xEM05_Series_Network_Application_Note_V1.0` | `AT+COPS`, `AT+QCFG="nwscanmode"`, HPLMN/oos timers | Network selection and RAT bitmap mapping |
| `Quectel_EC20-CN-HDLG_软件版本变更说明_V0908` | Target package `EC20CNHDLGR09A08M1G`: SMS URC port, Unicom SMS fix, bad-SIM detection, ECM/RNDIS/MBIM | Firmware-aware SMS URC setup and ECM data path |
| `EC2x&EG2x&EG9x&EM05_Series_AT_Commands_Manual` V2.2 / QCFG V1.6 | `AT+QENG` field order, `AT+COPS=?` tuple order, `AT+CPBW`, `AT+CNMA`, `AT+QCFG="urcport/sms"` | Current parsers and phonebook/scan implementation |
| `EC2xEG2xEG9xEM05系列_MUX_应用指导_V1.0` | CMUX is supported on UART1 only; USB exposes separate interfaces | No CMUX needed; the HAL opens one AT interface |
| `EC2xEG2xEG9xEM05系列_QSIMCFG_AT命令手册_V1.0` | `AT+QSIMCFG="slot_status"`, `"app_type"`, `"atr"`, physical SIM enable/disable | `getIccCardStatus`, `getSimSlotsStatus`, AT R, UICC enablement |
| `EC2xEG9xEG2x-GEM05_Series_IMS_Application_Note_V1.0` | `AT+QCFG="ims"`, `AT+QMBNCFG`; VoLTE capability/MBN | AOSP `ImsStack` is the IMS service; modem MBN must expose VoLTE (`ims` returns `1,1`) |
| `EC2xEG9xEG2x-GEM05系列_MMS_应用指导_V1.1` | `AT+QICSGP` + `AT+QIACT` for the MMS PDP, `AT+QMMS*` for the MMS client | Data path uses the same PDP activation; MMS is an app-layer service over data |
| `EC2xEG9xEG2x-G系列_ATT_Data-Only_软件配置指导_V1.0` | Voice/ECC can be disabled for data-only SKUs | Not applied; this HAL is voice-capable |

## AIDL to AT mapping (core paths)

| AIDL request | Backend action |
| --- | --- |
| `IRadioModem.getImei` / `getImeisv` / `getBasebandVersion` | `AT+CGSN` / IMEISV derived from IMEI (SVN 00) / `AT+CGMR` |
| `IRadioModem.setRadioPower` | `AT+CFUN=0/1` |
| `IRadioNetwork.getVoiceRegistrationState` / `getDataRegistrationState` | `AT+CREG?` / `AT+CEREG?` (fallback `AT+CGREG?`) |
| `IRadioNetwork.getOperator` | `AT+COPS?` (+ numeric-format query) |
| `IRadioNetwork.getSignalStrength` | `AT+CSQ`, `AT+QENG="servingcell"` |
| `IRadioNetwork.getCellInfoList` | `AT+QENG="servingcell"` (fallback registration identity) |
| `IRadioNetwork.getAvailableNetworks` | `AT+COPS=?` |
| `IRadioNetwork.setNetworkSelectionMode*` | `AT+COPS=0` / `AT+COPS=1,2,"<plmn>"` |
| `IRadioNetwork.getAllowedNetworkTypesBitmap` | `AT+QCFG="nwscanmode"` |
| `IRadioSim.getIccCardStatus` | `AT+CPIN?`, `AT+QCCID`/`AT+CCID`, `AT+CIMI`, `AT+QSIMCFG="atr"/"app_type"` |
| `IRadioSim.getSimPhonebookCapacity` / `Records` / `updateSimPhonebookRecords` | `AT+CPBS?`, `AT+CPBR`, `AT+CPBW` | used/total records and write/delete |
| `IRadioNetwork.startNetworkScan` | `AT+COPS=?` | parsed operators are delivered as `CellInfo[]` in `NetworkScanResult` |
| `IRadioSim.iccIoForApp` | `AT+CRSM` |
| `IRadioSim.iccOpenLogicalChannel` / `iccTransmitApdu*` | `AT+CCHO`, `AT+CGLA`; basic channel `AT+CSIM` |
| `IRadioSim.supplyIccPin/Puk` | `AT+CPIN` |
| `IRadioVoice.getCurrentCalls` | `AT+CLCC` |
| `IRadioVoice.dial` / `acceptCall` / `hangup` | `ATD<num>;` / `ATA` / `ATH` or `AT+CHLD=1<idx>` |
| `IRadioVoice.sendDtmf` | `AT+VTS="<digit>"` |
| `IRadioVoice.sendUssd` | `AT+CUSD=1,"<ussd>",15` |
| `IRadioMessaging.sendSms` | `AT+CMGF=0`, `AT+CMGS=<tpdu len>` + PDU + Ctrl-Z |
| `IRadioMessaging.getSmscAddress` | `AT+CSCA?` |
| `IRadioData.setupDataCall` | `AT+QICSGP`, `AT+QNETDEVCTL=1,<cid>,1` (fallback `AT+QIACT`/`AT+CGACT`), then DHCP/existing-address |
| `IRadioData.deactivateDataCall` | `AT+QNETDEVCTL=0,<cid>,1` / `AT+QIDEACT` |
| `IRadioConfig.getSimSlotsStatus` | `AT+QSIMCFG="slot_status",1` |

## Phantom call at boot

EC20 reports an internal **data** call through `AT+CLCC`:

```text
+CLCC: 1,1,0,1,0,"",128
```

Fields are `<idx>,<dir>,<stat>,<mode>,<mpty>,...`; `mode=1` is a data call,
not voice.  Passing it through `IRadioVoice.getCurrentCalls` made Telecom
show an active call with a restricted number ("Private number 1").  The HAL
now filters `+CLCC` to `mode=0` (voice), both in `getCurrentCalls` and in the
call-state poll, so the phantom call disappears.

## SIM reboot dialog

AOSP `UiccSlot.onIccSwap()` prompts "SIM added / restart your device" when
`config_hotswapCapable` is false, regardless of HAL hot-plug support.  The
device overlay now sets:

```xml
<!-- device/open-rk3588/r58x/overlay/frameworks/base/core/res/res/values/config.xml -->
<bool name="config_hotswapCapable">true</bool>
```

and `system.img` was rebuilt.  This suppresses the reboot dialog; HAL-side
hot-plug handling then reinitializes the card via `AT+QSIMDET=1,1` /
`+QSIMSTAT` / CFUN cycle.

## SIM insertion and RF diagnosis

Two independent issues can make the UI show "no signal":

1. **The modem had not initialized an already-inserted SIM.**  With
   `AT+QSIMDET: 0,1` (detection disabled) and the module already powered on,
   `AT+CPIN?` kept returning `+CME ERROR: 10` and `AT+QSIMSTAT?` returned
   `0,0`.  A single `AT+CFUN=0` / `AT+CFUN=1` cycle produced:

   ```
   +CPIN: READY
   +QUSIM: 1
   +QSIMSTAT: 0,1
   ```

   `initialize()` now checks `AT+CPIN?`; when it is not READY (and no
   PIN/PUK prompt is pending) it performs one CFUN power cycle and waits up
   to 10 s.

   For insertion while Android is already running, the HAL enables
   `AT+QSIMDET=1,1` and `AT+QSIMSTAT=1` by default:

   ```
   sim_hotplug=2   # 1 = USIM_PRESENCE active-low, 2 = active-high (default), 0 = off
   ```

   The r58x/EC20 board uses an **active-high** `USIM_PRESENCE`: enabling
   active-low makes the module report the card as removed after a power
   cycle.  On a `+QSIMSTAT: 1,1` insertion URC the HAL runs the CFUN cycle
   and sends `simStatusChanged`; on `1,0` it reports removal.  Set
   `sim_hotplug=0` only if the board does not wire `USIM_PRESENCE` at all
   (runtime insertion then needs airplane mode or a HAL restart).

2. **The received RF level is extremely low.**  On the same device after the
   SIM initialized:

   ```
   +QNWINFO: "TDD LTE","46000","LTE BAND 40",39148
   +QENG: "servingcell","NOCONN","LTE","TDD",460,00,1989F90,388,
           39148,40,5,5,84D0,-126,-11,-94,-1,1
   +CSQ: 9,99
   ```

   Band 40 (2.3 GHz), RSRP -124…-127 dBm, RSRQ -9…-12 dB, SINR ≈ 0…-3 dB
   is at/below the usable threshold; registration succeeds in idle but the
   UI shows 0–1 bar and data will be unreliable.  Check the main antenna,
   antenna matching, band support, and location/coverage.  CSQ 9 (RSSI
   -95 dBm) is not the limiting metric on LTE; RSRP is.

The HAL also lacked **unsolicited signal-strength indications**, which is
why telephony showed all fields as `VALUE_UNAVAILABLE` even when registered.
It now polls `AT+CSQ` + `AT+QENG="servingcell"` every 5 s and sends
`IRadioNetworkIndication.currentSignalStrength` on change; telephony reports
`level=1` for the RSRP above.

## SIM absent behaviour

The HAL is started and registers all AIDL services even when no SIM is
inserted (the current device state):

* `AT+CPIN?` returning `+CME ERROR: 10/13` or `+CPIN: NOT INSERTED` maps to
  `CardStatus.STATE_ABSENT`; `applications` is empty.
* `getImsiForApp`, data setup, calls and SMS return `MODEM_ERR` or
  `RADIO_NOT_AVAILABLE`; the service never blocks or crashes.
* `+CPIN`, `+QSIMSTAT` and `+QUSIM` URCs (and `RDY`) trigger
  `simStatusChanged`/`simSlotsStatusChanged`, so inserting a SIM at runtime
  makes telephony re-read the card without restarting the HAL.
* `getIccCardStatus` is answered from live AT queries, not a boot-time cache.

## Voice calls on an LTE-only site

Calling `10086` on the current bench site was reproduced at the AT layer:

```text
ATD10086;                 -> OK
+CLCC: 2,0,2,0,0,"10086",129   # voice call still DIALING
+CEER: 0,21                    # call rejected
AT+CREG?                  -> +CREG: 0,2   # searching GSM
AT+CSQ                    -> +CSQ: 99,99  # no 2G signal
AT+QENG="servingcell"     -> +QENG: "servingcell","SEARCH"
```

The LTE serving cell remains registered before the call, but the module cannot
keep the LTE connection while placing a CS call.  It performs CS fallback to
GSM/UMTS; on this site there is no GSM coverage, so voice registration drops
to SEARCH and the UI correctly shows 0 bars until the modem re-attaches to
LTE.  This is not a HAL signal-reporting bug.

The modem also has no VoLTE fallback:

```text
AT+QCFG="ims"       -> +QCFG: "ims",0,0
AT+QMBNCFG="List"   -> ... "NoV_OpenMkt-Commercial-CMCC" active
```

`AT+QCFG="ims",1` changes the first field to 1 but `<VoLTE_cap>` remains 0;
the active CMCC MBN is a `NoV` (no VoLTE) profile.  Forcing
`AT+QCFG="nwscanmode",1` and rebooting confirmed that GSM cannot register
here (`+CREG: 0,2`, `+CSQ: 99,99`).  Both settings were restored to
`nwscanmode=0` and `ims=0` afterwards.

To make voice calls at this site one of these is required:

* 2G/3G coverage for CS fallback (or a different location/antenna),
* a CMCC VoLTE MBN and VoLTE capability in the modem (plus the corresponding
  Android IMS stack), or
* a module/firmware variant whose VoLTE path is enabled by the carrier.

The HAL now parses `AT+CEER` into `LastCallFailCause`, so a failed call is
reported as cause 21 rather than a generic modem error.

## IMS/VoLTE service

The IMS service is the complete AOSP 17 `ImsStack` module (system_ext
privileged app plus `libimsstack.so`, ImsConfig, ImsRegistration, ImsSms and
media support).  It is added to the r58x product by
`product/radio-ril-quectel.mk`:

```make
PRODUCT_PACKAGES += ImsStack
```

Device configuration selects it and enables VoLTE:

* `device/open-rk3588/r58x/overlay/frameworks/base/core/res/res/values/config.xml`
  sets `config_device_volte_available=true`, and leaves VT/WFC off.
* `device/open-rk3588/r58x/overlay/packages/services/Telephony/res/values/config.xml`
  sets `config_ims_mmtel_package`/`config_ims_rcs_package` to
  `com.android.imsstack`.
* `packages/apps/CarrierConfig/assets/carrier_config_carrierid_1435_China-Mobile.xml`
  sets `carrier_volte_available_bool=true`, the CMCC IMS package override and
  emergency-first-over-IMS for carrier ID 1435.

This makes the framework bind `ImsStack` as the device MMTEL service instead
of the carrier/device default being empty.  It is deliberately **not** a
reimplementation of SIP/RTP in the radio HAL.

The modem side still needs VoLTE capability.  With the current
`NoV_OpenMkt-Commercial-CMCC` MBN, `AT+QCFG="ims"` is `0,0` (or `1,0` when
forced), so `ImsStack` has no VoLTE bearer to register over.  A CMCC VoLTE MBN
must be loaded, and `AT+QCFG="ims"` must return `1,1`, before IMS registration
can succeed.  In that state the AOSP stack needs the carrier IMS APN/PDN; the
current EC20 ECM path exposes one USB network interface, so multi-PDN/IMS APN
support on the modem is a prerequisite.

Build the pieces with:

```sh
m ImsStack TeleService CarrierConfig framework-res systemextimage
```

## Firmware EC20CNHDLGR09A08M1G

The supplied update package is `EC20CNHDLGR09A08M1G` (MDM9607, `update/`).
The module now runs this version; `initialize()` reads `AT+CGMR` for
diagnostics and probes optional commands, so the HAL still runs on older
R09A03 firmware as well.

R09A08-relevant adaptation:

* `AT+QCFG="urcport/sms"` is queried.  Value `1` routes SMS URCs to UART2
  only; the HAL resets it to `0` (default/USB AT) so `+CMT`/`+CDS` keep
  arriving on `/dev/ttyUSB2`.
* `AT+CNMI=2,1,0,1,0` is preferred (`ds=1` gives a direct `+CDS` PDU).
  `ds=2` only produces `+CDSI` and is used only as a fallback.
* `AT+CPMS="SM","SM","SM"` selects SIM storage for `+CMTI`/`AT+CMGW`.
* `AT+QCFG="urc_cause_support",63` is attempted to enable ESM/EMM/CP/GMM/MM/SM
  rejection URCs.  The current EC20-CN-HDLG R09A08 build returns `ERROR` for
  this SKU query, so the command is best-effort and rejection URCs remain
  unavailable here.
* `AT+QENG` serving-cell parsing follows the V2.2 manual: GSM `<rxlev>` is
  field 11, WCDMA `<rscp>/<ecio>` are fields 11/12, and LTE `<tac>` is hex.
* `AT+COPS=?` tuples are `(<stat>,"<long>","<short>","<numeric>"[,<Act>])`;
  the previous parser read the long name as the PLMN.  Scan results are now
  also returned in `NetworkScanResult.networkInfos`.
* `AT+CPBW` implements insert/update/delete; capacity reports both used and
  total SIM ADN records.

### ECM data path on this board

`AT+QNETDEVCTL` is not implemented by the EC20-CN-HDLG firmware
(`AT+QNETDEVCTL=?` returns `ERROR` on both R09A03 and R09A08).  The HAL falls back to
`AT+QIACT`/`AT+CGACT`; an already-active context is recognized through
`AT+CGACT?` instead of being treated as an activation failure.

The Connectivity module in Android V+ tracks `usb\d+` as Ethernet by
default.  That made usb0 a second network agent and raced the RIL DHCP.
The r58x `ConnectivityOverlay` sets `config_ethernet_iface_regex` to
`eth\d+`, so usb0 belongs only to the cellular RIL.  `DataConnection`
reports the address actually present on the interface, not a stale static
fallback.

## Integration

1. Add the sepolicy directory in `BoardConfig.mk` (board configuration is
   evaluated before product makefiles):

   ```make
   BOARD_SEPOLICY_DIRS += vendor/valentinliu0/radio-ril-quectel/sepolicy
   ```

2. Inherit the product fragment from the device product makefile:

   ```make
   $(call inherit-product, vendor/valentinliu0/radio-ril-quectel/product/radio-ril-quectel.mk)
   ```

3. Kernel config for the USB data path (ECM example):

   ```
   CONFIG_USB_USBNET=y
   CONFIG_USB_NET_CDCETHER=y
   CONFIG_USB_SERIAL=y
   CONFIG_USB_SERIAL_OPTION=y
   ```

   For RNDIS use `CONFIG_USB_NET_RNDIS_HOST=y` and
   `AT+QCFG="usbnet",3` instead.

4. Make the AT port accessible to the `radio` user.  The platform labels
   `/dev/ttyUSB*` as `usb_serial_device`; the policy in `sepolicy/` allows
   both `usb_serial_device` and `radio_device`.  A typical ueventd rule is:

   ```
   /dev/ttyUSB*   0660   radio   radio
   ```

5. Module provisioning (once, persisted in the module):

   ```
   AT+QCFG="usbnet",1     # ECM (or 3 for RNDIS)
   AT+QCFG="ims",1        # requires a VoLTE-capable MBN; see the IMS section
   ```

   Reboot/power-cycle the module after changing `usbnet`.  Alternatively set
   `provision_usbnet=1` in `radio-ril-quectel.conf`; the HAL then performs the
   `usbnet` change and one `AT+CFUN=1,1` reset on the first boot where the
   module is not in ECM/RNDIS mode.  Leave it `0` if the module is provisioned
   by the factory/firmware.

   A module left in QMI mode (`AT+QCFG="usbnet"` returns `0`) exposes no
   `usb0`/`rndis0` interface; AT commands alone cannot carry IP traffic in
   that mode.

### If init reports "incorrect label"

The binary must be labelled `hal_radio_default_exec`:

```
init: Could not start service 'vendor.radio-quectel' ... labeled "u:object_r:vendor_file:s0" ...
```

`vendor_file_contexts` already contains the rule, and a freshly built
`vendorimage` labels the file correctly.  A file copied with `adb push`/`adb
sync` after the image build keeps the generic `vendor_file` label.  On a
remounted (overlayfs) device:

```
adb root
adb remount
adb shell restorecon -v /vendor/bin/hw/android.hardware.radio-service.quectel
adb shell start vendor.radio-quectel
```

or reflash the vendor/super image produced by `m vendorimage` (preferred, the
label is part of the image).  Verify with:

```
adb shell ls -Z /vendor/bin/hw/android.hardware.radio-service.quectel
# u:object_r:hal_radio_default_exec:s0
```

6. Voice audio is not carried by USB AT.  EC20 exposes call audio on the PCM
   interface (hardware design manual §3.12), so the board audio HAL/codec must
   route PCM; this HAL only reports call state.  Interfaces 6–8 (USB audio)
   are optional and disabled by default.

## Build

```sh
source build/envsetup.sh
lunch r58x-trunk_staging-eng
m android.hardware.radio-service.quectel
```

The generated default bases can be refreshed after an AIDL update with:

```sh
ANDROID_BUILD_TOP=$PWD/../../.. tools/gen_hal_defaults.py
```

## Adding another module

Implement `quectel::modem::ModemBackend` (see `modem/ModemBackend.h`) for the
new family, add it to `createModemBackend()` in
`src/modem/BackendFactory.cpp`, and select it in
`/vendor/etc/radio-ril-quectel.conf`:

```
backend=quectel
```

The HAL, AIDL plumbing and URC fan-out stay unchanged.  A family that also
speaks AT can reuse `AtChannel` and `AtUtil`; one that uses QMI/MBIM can
implement the same interface over its own transport.

## Limitations

* Only one logical modem / one physical SIM slot is reported.
* The ECM/RNDIS data path configures IPv4 only; DHCPv6/SLAAC is not
  implemented.
* IMS is delegated to the AOSP `ImsStack`; it needs a carrier IMS PDN and a
  VoLTE-capable modem MBN.  The current EC20-CN MBN is `NoV` (`AT+QCFG="ims"`
  reports `0,0`), so VoLTE cannot register on this SIM/firmware without a
  Quectel CMCC VoLTE MBN.
* SAP, eSIM profile management and STK proactive commands are not implemented;
  STK envelope/terminal-response requests are acknowledged without forwarding.
* `data_mode=ppp` is reserved.  AOSP 17 does not ship `external/ppp`; use ECM
  or RNDIS, or provide a pppd binary separately.
* `getAvailableNetworks`/`startNetworkScan` use `AT+COPS=?`, which can take
  tens of seconds; the HAL worker is serialized during that time while URCs
  continue to be processed.
* Cell information is limited to the serving cell reported by
  `AT+QENG="servingcell"` (with a registration-based fallback).
* Some EC20 firmwares do not implement `AT+QSIMCFG` or `AT+QNETDEVCTL`; the
  HAL falls back to `AT+CCID`/`AT+CIMI` and `AT+QICSGP` +
  `AT+QIACT`/`AT+CGACT` + `AT+CGDCONT` as appropriate.
* Do not enable the legacy prebuilt Quectel RIL (`vendor/quectel/ec20` with
  `VENDOR_QUECTL_HAVE_RIL=true`) on the same device: both packages declare
  the same `android.hardware.radio.*` instances.

## Verification

* Built for `r58x-trunk_staging-eng` with
  `m android.hardware.radio-service.quectel` (clean, no warnings).
* `m check-vintf-all` accepts the radio instances; its only reported
  incompatibility is the pre-existing `mapper@6.0/generic` instance.
* `m selinux_policy` builds with the added domain rules (no neverallow
  violations).
* The HAL binary and its V5 NDK libraries link only against AOSP-provided
  modules.
* On the actual r58x + EC20 device (now `EC20CNHDLGR09A08M1G`) the following
  was exercised after the HAL, the device overlay and the connectivity RRO
  were deployed:

  | Check | Observed |
  | --- | --- |
  | AIDL services | modem/network/sim/voice/data/messaging/config registered |
  | `AT+CGMR` | `EC20CNHDLGR09A08M1G` logged at init |
  | SMS URC port | default `+QCFG: "urcport/sms",0`; setting it to 1 is reset by HAL to 0 |
  | SIM recovery | `+QCFG: "sim/recovery",3,0,0` (software recovery disabled; hardware `QSIMDET` is used) |
  | SIM | `gsm.sim.state=LOADED`, phonebook capacity `0/500` |
  | Phone number | `dumpsys isub`: `number=+8619834311233` |
  | Phonebook | `AT+CPBW=1,...` / `AT+CPBR=1` / `AT+CPBW=1` verified on SIM; capacity `0/500` |
  | Signal | `+QENG` LTE RSRP around -105 dBm, `currentSignalStrength` emitted |
  | Data | `MOBILE[LTE] CONNECTED`, `usb0=192.168.225.27/24`, HTTP response from the carrier probe |
  | Ethernet | overlay regex `eth\d+`; `usb0` no longer tracked as Ethernet |
  | AT data fallback | `AT+QNETDEVCTL`/`AT+QIACT` errors are treated as already-active when `AT+CGACT?` reports the context up |

  `AT+COPS=?` was also verified directly as
  `+COPS: (2,"CHINA MOBILE","CMCC","46000",7),,(0-4),(0-2)`; this previously
  exposed the long-name/numeric mix-up fixed in `scanOperators()`.

* IMS service integration was exercised after pushing `ImsStack`,
  `TeleService`, `CarrierConfig` and `framework-res`: `dumpsys activity
  services` shows `com.android.imsstack/.imsservice.ImsService` bound from
  `com.android.phone`, and ImsStack logs show its MMTEL feature manager.
  Its advertised capabilities remain `Voice: false...` because the modem MBN
  has no VoLTE (`AT+QCFG="ims"` is `1,0` even when forced); there is no IMS
  registration to expose.  This is the expected state until a CMCC VoLTE MBN
  and IMS PDN are available.
* Calls and SMS were not placed to a live destination during this run.
  Call-state filtering and SMS PDU/CNMI paths are compiled and the AT
  commands were validated against the V2.2/QCFG V1.6 manuals.
* IMEI SV: the EC20 AT set exposes `AT+CGSN` (IMEI) and `AT+CGSN=0` (SN),
  but no IMEISV command.  The HAL therefore returns the 16-digit IMEISV
  `first 14 IMEI digits + "00"` and reports `ImeiInfo.svn = "00"`; this
  replaces the previous invalid 17-digit `IMEI + "00"`/empty SVN.
* `.software/` (QFirehose source) was removed from the radio source tree;
  the HAL/vendor image build no longer has the duplicate `QFirehose` module.
