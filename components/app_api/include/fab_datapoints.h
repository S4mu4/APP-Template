/* fab_datapoints.h - canonical datapoint registry
 *
 * The shared vocabulary every app and every gateway codes against. An app emits
 * FAB_DP_LIGHT_BRIGHTNESS and it dims a Hue bulb, a KNX dimmer, a Zigbee light or a
 * DMX channel - the driver on whichever board hosts the device does the translation.
 *
 * THREE RULES, no exceptions:
 *
 *  1. ABSOLUTE STATE, NEVER RELATIVE.  "brightness = 50%", never "brightness += 10".
 *     Retransmission after a lost ACK must be harmless. This is what makes the
 *     whole reliability model work across every bridge.
 *
 *  2. FIXED ENCODING PER ID.  The unit and scaling below are part of the contract.
 *     A driver may not reinterpret them.
 *
 *  3. UNKNOWN IDS ARE FORWARDED, NOT DROPPED.  A relay that does not understand a
 *     datapoint still routes it. Only the destination driver needs to know it.
 *
 * ID SPACE
 *   0x0000-0x00FF  primitives
 *   0x0100-0x01FF  lighting
 *   0x0200-0x02FF  covers, blinds, doors
 *   0x0300-0x03FF  climate
 *   0x0400-0x04FF  environment sensing
 *   0x0500-0x05FF  safety and detection
 *   0x0600-0x06FF  energy
 *   0x0700-0x07FF  security and access
 *   0x0800-0x08FF  media and audio
 *   0x0900-0x09FF  appliances
 *   0x0A00-0x0AFF  water, irrigation, pool
 *   0x0B00-0x0BFF  EV, solar, storage
 *   0x0C00-0x0CFF  input devices
 *   0x0D00-0x0DFF  wellbeing and specialty
 *   0x0E00-0x0EFF  system and diagnostics
 *   0x0F00-0x0FFF  screens and widgets
 *   0x1000-0x10FF  motion, servos, actuators
 *   0x1100-0x11FF  robotics
 *   0x1200-0x12FF  images and blobs
 *   0xF000-0xFFFF  vendor private (never standardised)
 */

#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------
 * Wire format
 * ------------------------------------------------------------------ */
typedef struct __attribute__((packed)) {
    uint16_t id;            /* fab_dp_id_t */
    uint8_t  op    : 3;     /* fab_dp_op_t  - set / get / report / ... */
    uint8_t  flags : 5;     /* fab_dp_flags_t - quality */
    uint8_t  len;           /* bytes in value[]; 0 for GET */
    uint8_t  value[];
} fab_dp_t;

/* ------------------------------------------------------------------
 * Operations. EVERY datapoint is settable, readable and subscribable -
 * there is no separate "set" and "read" id. The operation is a field,
 * which costs zero extra bytes and halves the registry.
 *
 * fab_dp_dir(id) says which operations are valid for a given id:
 * DOORBELL is REPORT-only, SYS_REBOOT is SET-only, most are BOTH.
 * ------------------------------------------------------------------ */
typedef enum {
    FAB_OP_REPORT      = 0,  /* unsolicited current value - the common case */
    FAB_OP_SET         = 1,  /* command a value (absolute state, always) */
    FAB_OP_GET         = 2,  /* request current value; len = 0 */
    FAB_OP_RESPONSE    = 3,  /* reply to a GET */
    FAB_OP_SUBSCRIBE   = 4,  /* report on change; value = min interval ms */
    FAB_OP_UNSUBSCRIBE = 5,
    FAB_OP_ERROR       = 6,  /* value = int16 error code */
} fab_dp_op_t;

typedef enum {
    FAB_DPF_NONE      = 0,
    FAB_DPF_INVALID   = 1 << 0,  /* sensor fault / value not available */
    FAB_DPF_STALE     = 1 << 1,  /* last known, source unreachable */
    FAB_DPF_ESTIMATED = 1 << 2,  /* interpolated or inferred */
    FAB_DPF_ARRAY     = 1 << 3,  /* value[] is N repeats of the base type */
    FAB_DPF_DELTA_OK  = 1 << 4,  /* RESERVED - do not use, see rule 1 */
} fab_dp_flags_t;

/* ------------------------------------------------------------------
 * Encoding conventions - memorise these four
 * ------------------------------------------------------------------
 *   PERCENT   uint16   0 .. 65535 maps to 0 .. 100%   (not 0..100 - resolution)
 *   TEMP      int16    hundredths of degC             (2350 = 23.50 degC)
 *   TIME_MS   uint32   milliseconds
 *   EPOCH     uint32   unix seconds, UTC
 * Everything else states its unit inline.
 * ------------------------------------------------------------------ */

typedef enum {

/* ==================================================================
 * 0x00xx  PRIMITIVES - use only when nothing specific fits
 * ================================================================== */
FAB_DP_RAW                  = 0x0000, /* opaque; protocol gateways REFUSE this */
FAB_DP_BOOL                 = 0x0001, /* uint8  0|1 */
FAB_DP_PERCENT              = 0x0002, /* uint16 PERCENT */
FAB_DP_INT                  = 0x0003, /* int32 */
FAB_DP_UINT                 = 0x0004, /* uint32 */
FAB_DP_FLOAT                = 0x0005, /* IEEE754 float32 */
FAB_DP_ENUM                 = 0x0006, /* uint8 */
FAB_DP_STRING               = 0x0007, /* UTF-8, no NUL, len in header */
FAB_DP_TIMESTAMP            = 0x0008, /* EPOCH */
FAB_DP_DURATION             = 0x0009, /* TIME_MS */
FAB_DP_COUNTER              = 0x000A, /* uint32 monotonic */
FAB_DP_BLOB_REF             = 0x000B, /* uint32 blob id - see 0x12xx */

/* meta - enumeration and description, so a screen or app can discover
 * a device it has no prior knowledge of */
FAB_DP_META_LIST_PORTS      = 0x0010, /* GET -> uint16[] of port ids */
FAB_DP_META_DESCRIBE_PORT   = 0x0011, /* GET uint16 port -> fab_port_desc_t */
FAB_DP_META_LIST_DP         = 0x0012, /* GET -> uint16[] of dp ids supported */
FAB_DP_META_VENDOR          = 0x0013, /* UTF-8 */
FAB_DP_META_MODEL           = 0x0014, /* UTF-8 */
FAB_DP_META_SERIAL          = 0x0015, /* UTF-8 */

/* ==================================================================
 * 0x01xx  LIGHTING            KNX DPT 1.001/5.001/232 - ZCL OnOff/Level/Color
 * ================================================================== */
FAB_DP_LIGHT_SWITCH         = 0x0100, /* uint8  0=off 1=on */
FAB_DP_LIGHT_BRIGHTNESS     = 0x0101, /* uint16 PERCENT */
FAB_DP_LIGHT_COLOR_XY       = 0x0102, /* uint16 x, uint16 y  (CIE 1931, /65535) */
FAB_DP_LIGHT_COLOR_HS       = 0x0103, /* uint16 hue(0..65535=360deg), uint16 sat */
FAB_DP_LIGHT_COLOR_RGB      = 0x0104, /* uint8 r,g,b */
FAB_DP_LIGHT_COLOR_RGBW     = 0x0105, /* uint8 r,g,b,w */
FAB_DP_LIGHT_COLOR_RGBWW    = 0x0106, /* uint8 r,g,b,ww,cw */
FAB_DP_LIGHT_COLOR_TEMP     = 0x0107, /* uint16 kelvin */
FAB_DP_LIGHT_TRANSITION     = 0x0108, /* TIME_MS - applies to the next command */
FAB_DP_LIGHT_EFFECT         = 0x0109, /* enum: 0 none 1 colorloop 2 candle
                                         3 fireplace 4 breathe 5 strobe */
FAB_DP_LIGHT_SCENE_RECALL   = 0x010A, /* uint16 scene id */
FAB_DP_LIGHT_SCENE_STORE    = 0x010B, /* uint16 scene id */
FAB_DP_LIGHT_CIRCADIAN      = 0x010C, /* uint8 0=off 1=follow sun */
FAB_DP_LIGHT_GROUP          = 0x010D, /* uint16 group id - driver-side fan-out */
FAB_DP_LIGHT_DMX_RAW        = 0x010E, /* uint8[] channel values, FAB_DPF_ARRAY */
FAB_DP_LIGHT_PIXEL_FRAME    = 0x010F, /* uint8[] RGB triplets - LED strips */

/* ==================================================================
 * 0x02xx  COVERS - BLINDS - DOORS      KNX DPT 1.008/5.001 - ZCL WindowCovering
 * ================================================================== */
FAB_DP_COVER_POSITION       = 0x0200, /* uint16 PERCENT (0=closed 65535=open) */
FAB_DP_COVER_TILT           = 0x0201, /* uint16 PERCENT slat angle */
FAB_DP_COVER_COMMAND        = 0x0202, /* enum: 0 open 1 close 2 stop 3 step_up
                                         4 step_down */
FAB_DP_COVER_LOCKOUT        = 0x0203, /* enum: 0 none 1 wind 2 rain 3 ice
                                         4 manual - refuses movement */
FAB_DP_DOOR_POSITION        = 0x0204, /* uint16 PERCENT - garage, gate */
FAB_DP_DOOR_COMMAND         = 0x0205, /* enum: 0 open 1 close 2 stop */
FAB_DP_DOOR_SAFETY_BEAM     = 0x0206, /* uint8 0=clear 1=obstructed */
FAB_DP_AWNING_POSITION      = 0x0207, /* uint16 PERCENT */
FAB_DP_SKYLIGHT_POSITION    = 0x0208, /* uint16 PERCENT */
FAB_DP_VENT_POSITION        = 0x0209, /* uint16 PERCENT - greenhouse, louvres */

/* ==================================================================
 * 0x03xx  CLIMATE                      KNX DPT 9.001/20.102 - ZCL Thermostat
 * ================================================================== */
FAB_DP_TEMP_CURRENT         = 0x0300, /* int16 TEMP */
FAB_DP_TEMP_SETPOINT        = 0x0301, /* int16 TEMP */
FAB_DP_TEMP_SETPOINT_HEAT   = 0x0302, /* int16 TEMP - dual setpoint systems */
FAB_DP_TEMP_SETPOINT_COOL   = 0x0303, /* int16 TEMP */
FAB_DP_HVAC_MODE            = 0x0304, /* enum: 0 off 1 heat 2 cool 3 auto
                                         4 fan_only 5 dry */
FAB_DP_HVAC_ACTION          = 0x0305, /* enum: 0 idle 1 heating 2 cooling
                                         3 fan 4 defrost - reported, not commanded */
FAB_DP_HVAC_PRESET          = 0x0306, /* enum: 0 comfort 1 eco 2 away 3 night
                                         4 frost_protect 5 boost */
FAB_DP_FAN_SPEED            = 0x0307, /* uint16 PERCENT */
FAB_DP_FAN_STAGE            = 0x0308, /* enum: 0 off 1 low 2 med 3 high 4 auto */
FAB_DP_VALVE_POSITION       = 0x0309, /* uint16 PERCENT - TRV, underfloor loop */
FAB_DP_HUMIDITY_CURRENT     = 0x030A, /* uint16 PERCENT */
FAB_DP_HUMIDITY_SETPOINT    = 0x030B, /* uint16 PERCENT */
FAB_DP_HRV_BYPASS           = 0x030C, /* uint8 0=closed 1=open */
FAB_DP_HRV_FILTER_LIFE      = 0x030D, /* uint16 PERCENT remaining */
FAB_DP_UNDERFLOOR_LOOP      = 0x030E, /* uint8 loop id + uint16 PERCENT */
FAB_DP_TOWEL_RAIL           = 0x030F, /* uint8 0|1 */
FAB_DP_MIRROR_DEMIST        = 0x0310, /* uint8 0|1 */
FAB_DP_SNOW_MELT            = 0x0311, /* uint8 0|1 - driveway heating */
FAB_DP_WINDOW_OPEN_DETECT   = 0x0312, /* uint8 - pauses heating in that room */

/* ==================================================================
 * 0x04xx  ENVIRONMENT SENSING
 * ================================================================== */
FAB_DP_ILLUMINANCE          = 0x0400, /* uint32 lux */
FAB_DP_PRESSURE             = 0x0401, /* uint32 Pa */
FAB_DP_CO2                  = 0x0402, /* uint16 ppm */
FAB_DP_VOC_INDEX            = 0x0403, /* uint16 0..500 */
FAB_DP_PM25                 = 0x0404, /* uint16 ug/m3 */
FAB_DP_PM10                 = 0x0405, /* uint16 ug/m3 */
FAB_DP_NOISE_LEVEL          = 0x0406, /* uint16 dB x10 */
FAB_DP_UV_INDEX             = 0x0407, /* uint8 x10 */
FAB_DP_WIND_SPEED           = 0x0408, /* uint16 m/s x100 */
FAB_DP_WIND_DIRECTION       = 0x0409, /* uint16 degrees */
FAB_DP_RAIN_DETECTED        = 0x040A, /* uint8 0|1 */
FAB_DP_RAIN_RATE            = 0x040B, /* uint16 mm/h x10 */
FAB_DP_SOIL_MOISTURE        = 0x040C, /* uint16 PERCENT */
FAB_DP_SOIL_TEMP            = 0x040D, /* int16 TEMP */
FAB_DP_LEAF_WETNESS         = 0x040E, /* uint16 PERCENT */
FAB_DP_SNOW_DEPTH           = 0x040F, /* uint16 mm */
FAB_DP_LIGHTNING_DISTANCE   = 0x0410, /* uint8 km, 0xFF = none detected */
FAB_DP_AIR_QUALITY_INDEX    = 0x0411, /* uint16 */
FAB_DP_DEW_POINT            = 0x0412, /* int16 TEMP */
FAB_DP_RADON                = 0x0413, /* uint16 Bq/m3 */
FAB_DP_FORMALDEHYDE         = 0x0414, /* uint16 ug/m3 */
FAB_DP_LIGHT_SPECTRUM       = 0x0415, /* uint16[] band powers, FAB_DPF_ARRAY */

/* ==================================================================
 * 0x05xx  SAFETY AND DETECTION
 * ================================================================== */
FAB_DP_MOTION               = 0x0500, /* uint8 0|1 */
FAB_DP_OCCUPANCY            = 0x0501, /* uint8 0|1 - persistent, unlike motion */
FAB_DP_OCCUPANCY_COUNT      = 0x0502, /* uint8 people present */
FAB_DP_CONTACT              = 0x0503, /* uint8 0=closed 1=open */
FAB_DP_SMOKE                = 0x0504, /* uint8 0|1 */
FAB_DP_CO_ALARM             = 0x0505, /* uint8 0|1 carbon monoxide */
FAB_DP_GAS_ALARM            = 0x0506, /* uint8 0|1 combustible gas */
FAB_DP_WATER_LEAK           = 0x0507, /* uint8 0|1 */
FAB_DP_VIBRATION            = 0x0508, /* uint8 0|1 */
FAB_DP_GLASS_BREAK          = 0x0509, /* uint8 0|1 */
FAB_DP_TAMPER               = 0x050A, /* uint8 0|1 */
FAB_DP_FALL_DETECTED        = 0x050B, /* uint8 0|1 - elderly care */
FAB_DP_INACTIVITY_ALERT     = 0x050C, /* TIME_MS since last movement */
FAB_DP_CRY_DETECTED         = 0x050D, /* uint8 0|1 - baby monitor */
FAB_DP_BARK_DETECTED        = 0x050E, /* uint8 0|1 */
FAB_DP_FREEZE_WARNING       = 0x050F, /* uint8 0|1 - pipe protection */
FAB_DP_OVERFLOW             = 0x0510, /* uint8 0|1 */
FAB_DP_PRESENCE_MMWAVE      = 0x0511, /* uint8 0|1 - static presence radar */
FAB_DP_PRESENCE_DISTANCE    = 0x0512, /* uint16 cm */

/* ==================================================================
 * 0x06xx  ENERGY                       KNX DPT 13.010/14 - ZCL Metering
 * ================================================================== */
FAB_DP_POWER_ACTIVE         = 0x0600, /* int32 W - SIGNED, negative = export */
FAB_DP_POWER_REACTIVE       = 0x0601, /* int32 var */
FAB_DP_POWER_APPARENT       = 0x0602, /* uint32 VA */
FAB_DP_ENERGY_TOTAL         = 0x0603, /* uint32 Wh cumulative, never resets */
FAB_DP_ENERGY_IMPORT        = 0x0604, /* uint32 Wh */
FAB_DP_ENERGY_EXPORT        = 0x0605, /* uint32 Wh */
FAB_DP_VOLTAGE              = 0x0606, /* uint16 V x10 */
FAB_DP_CURRENT              = 0x0607, /* uint16 A x100 */
FAB_DP_POWER_FACTOR         = 0x0608, /* int16 x1000 */
FAB_DP_FREQUENCY            = 0x0609, /* uint16 Hz x100 */
FAB_DP_TARIFF               = 0x060A, /* enum: 0 normal 1 peak 2 offpeak 3 dynamic */
FAB_DP_PRICE_NOW            = 0x060B, /* int32 currency-minor per kWh */
FAB_DP_LOAD_SHED            = 0x060C, /* uint8 0|1 - demand response */
FAB_DP_POWER_LIMIT          = 0x060D, /* uint32 W cap */

/* ==================================================================
 * 0x07xx  SECURITY AND ACCESS          ZCL DoorLock / IAS ACE
 * ================================================================== */
FAB_DP_LOCK_STATE           = 0x0700, /* enum: 0 unlocked 1 locked 2 jammed
                                         3 unknown 4 open */
FAB_DP_LOCK_COMMAND         = 0x0701, /* enum: 0 unlock 1 lock */
FAB_DP_ALARM_STATE          = 0x0702, /* enum: 0 disarmed 1 armed_home
                                         2 armed_away 3 armed_night 4 pending
                                         5 triggered */
FAB_DP_ALARM_COMMAND        = 0x0703, /* enum: as above, commanded */
FAB_DP_ALARM_ZONE           = 0x0704, /* uint8 zone + uint8 state */
FAB_DP_DOORBELL             = 0x0705, /* uint8 1 = pressed (event) */
FAB_DP_USER_PRESENT         = 0x0706, /* uint16 user id + uint8 present */
FAB_DP_CREDENTIAL_READ      = 0x0707, /* uint8[] tag/card id */
FAB_DP_ACCESS_GRANTED       = 0x0708, /* uint16 user id */
FAB_DP_ACCESS_DENIED        = 0x0709, /* uint16 reason code */
FAB_DP_SIREN                = 0x070A, /* uint8 0=off 1=on 2=chirp */
FAB_DP_CAMERA_SNAPSHOT_REQ  = 0x070B, /* uint8 camera id - triggers capture */
FAB_DP_CAMERA_MOTION_ZONE   = 0x070C, /* uint8 zone id + uint8 active */
FAB_DP_INTERCOM_CALL        = 0x070D, /* enum: 0 idle 1 ringing 2 answered */

/* ==================================================================
 * 0x08xx  MEDIA AND AUDIO
 * ================================================================== */
FAB_DP_VOLUME               = 0x0800, /* uint16 PERCENT */
FAB_DP_MUTE                 = 0x0801, /* uint8 0|1 */
FAB_DP_TRANSPORT_COMMAND    = 0x0802, /* enum: 0 stop 1 play 2 pause 3 next
                                         4 prev 5 seek */
FAB_DP_TRANSPORT_STATE      = 0x0803, /* enum: 0 stopped 1 playing 2 paused
                                         3 buffering */
FAB_DP_SOURCE_SELECT        = 0x0804, /* uint8 source id */
FAB_DP_TRACK_TITLE          = 0x0805, /* UTF-8 */
FAB_DP_TRACK_ARTIST         = 0x0806, /* UTF-8 */
FAB_DP_TRACK_POSITION       = 0x0807, /* TIME_MS */
FAB_DP_TRACK_DURATION       = 0x0808, /* TIME_MS */
FAB_DP_EQ_BANDS             = 0x0809, /* int8[] dB per band, FAB_DPF_ARRAY */
FAB_DP_AUDIO_ZONE_JOIN      = 0x080A, /* uint16 zone id - multiroom grouping */
FAB_DP_AUDIO_SYNC_DEADLINE  = 0x080B, /* uint64 mesh-clock us - playout timing */
FAB_DP_AUDIO_FFT            = 0x080C, /* uint8[] band energies, FAB_DPF_ARRAY */
FAB_DP_TTS_SPEAK            = 0x080D, /* UTF-8 text to announce */
FAB_DP_CHIME                = 0x080E, /* uint8 chime id */
FAB_DP_PROJECTOR_POWER      = 0x080F, /* uint8 0|1 */
FAB_DP_SCREEN_POSITION      = 0x0810, /* uint16 PERCENT */
FAB_DP_VOICE_WAKE           = 0x0811, /* uint8 1 = wake word heard */
FAB_DP_VOICE_INTENT         = 0x0812, /* UTF-8 parsed intent */

/* ==================================================================
 * 0x09xx  APPLIANCES
 * ================================================================== */
FAB_DP_APPLIANCE_STATE      = 0x0900, /* enum: 0 off 1 idle 2 running 3 paused
                                         4 finished 5 error */
FAB_DP_APPLIANCE_PROGRAM    = 0x0901, /* uint8 program id */
FAB_DP_APPLIANCE_REMAINING  = 0x0902, /* TIME_MS */
FAB_DP_APPLIANCE_START      = 0x0903, /* uint8 1 = start now */
FAB_DP_APPLIANCE_DELAY      = 0x0904, /* TIME_MS delayed start */
FAB_DP_APPLIANCE_DOOR       = 0x0905, /* uint8 0=closed 1=open */
FAB_DP_OVEN_TEMP_SET        = 0x0906, /* int16 TEMP */
FAB_DP_OVEN_TEMP_CURRENT    = 0x0907, /* int16 TEMP */
FAB_DP_FRIDGE_ZONE_TEMP     = 0x0908, /* uint8 zone + int16 TEMP */
FAB_DP_HOB_ZONE_POWER       = 0x0909, /* uint8 zone + uint16 PERCENT */
FAB_DP_EXTRACTOR_SPEED      = 0x090A, /* uint16 PERCENT */
FAB_DP_COFFEE_BREW          = 0x090B, /* uint8 recipe id */
FAB_DP_VACUUM_COMMAND       = 0x090C, /* enum: 0 stop 1 clean 2 dock 3 spot */
FAB_DP_VACUUM_AREA          = 0x090D, /* uint8 room/zone id */
FAB_DP_VACUUM_BATTERY       = 0x090E, /* uint16 PERCENT */
FAB_DP_PET_FEEDER_DISPENSE  = 0x090F, /* uint16 grams */
FAB_DP_PET_DOOR_LOCK        = 0x0910, /* enum: 0 open 1 in_only 2 out_only 3 locked */
FAB_DP_MAILBOX_DELIVERY     = 0x0911, /* uint8 1 = post detected */
FAB_DP_WINE_ZONE_TEMP       = 0x0912, /* uint8 zone + int16 TEMP */

/* ==================================================================
 * 0x0Axx  WATER - IRRIGATION - POOL
 * ================================================================== */
FAB_DP_VALVE_OPEN           = 0x0A00, /* uint8 0|1 */
FAB_DP_FLOW_RATE            = 0x0A01, /* uint32 L/h */
FAB_DP_WATER_VOLUME         = 0x0A02, /* uint32 L cumulative */
FAB_DP_WATER_PRESSURE       = 0x0A03, /* uint32 Pa */
FAB_DP_TANK_LEVEL           = 0x0A04, /* uint16 PERCENT */
FAB_DP_IRRIGATION_ZONE      = 0x0A05, /* uint8 zone + uint8 on */
FAB_DP_IRRIGATION_DURATION  = 0x0A06, /* TIME_MS */
FAB_DP_PUMP_SPEED           = 0x0A07, /* uint16 PERCENT */
FAB_DP_POOL_PH              = 0x0A08, /* uint16 pH x100 */
FAB_DP_POOL_ORP             = 0x0A09, /* int16 mV */
FAB_DP_POOL_CHLORINE        = 0x0A0A, /* uint16 ppm x100 */
FAB_DP_POOL_TEMP            = 0x0A0B, /* int16 TEMP */
FAB_DP_POOL_COVER           = 0x0A0C, /* uint16 PERCENT */
FAB_DP_SAUNA_TEMP           = 0x0A0D, /* int16 TEMP */
FAB_DP_SAUNA_SESSION        = 0x0A0E, /* TIME_MS remaining */
FAB_DP_SOFTENER_SALT        = 0x0A0F, /* uint16 PERCENT */
FAB_DP_SOFTENER_REGEN       = 0x0A10, /* uint8 1 = regenerating */
FAB_DP_SUMP_PUMP            = 0x0A11, /* uint8 0|1 */
FAB_DP_LEGIONELLA_CYCLE     = 0x0A12, /* uint8 1 = run hot water cycle */
FAB_DP_AQUARIUM_PH          = 0x0A13, /* uint16 pH x100 */
FAB_DP_AQUARIUM_TEMP        = 0x0A14, /* int16 TEMP */
FAB_DP_FOUNTAIN_PUMP        = 0x0A15, /* uint16 PERCENT */

/* ==================================================================
 * 0x0Bxx  EV - SOLAR - STORAGE
 * ================================================================== */
FAB_DP_EV_CONNECTOR         = 0x0B00, /* enum: 0 unplugged 1 plugged 2 charging
                                         3 error */
FAB_DP_EV_CHARGE_ENABLE     = 0x0B01, /* uint8 0|1 */
FAB_DP_EV_CURRENT_LIMIT     = 0x0B02, /* uint16 A x10 - dynamic load balancing */
FAB_DP_EV_SESSION_ENERGY    = 0x0B03, /* uint32 Wh */
FAB_DP_EV_SOC               = 0x0B04, /* uint16 PERCENT - if the car reports it */
FAB_DP_EV_TARGET_SOC        = 0x0B05, /* uint16 PERCENT */
FAB_DP_EV_DEPART_TIME       = 0x0B06, /* EPOCH - schedules the charge */
FAB_DP_SOLAR_PRODUCTION     = 0x0B07, /* uint32 W */
FAB_DP_SOLAR_STRING_VOLTAGE = 0x0B08, /* uint8 string + uint16 V x10 */
FAB_DP_BATTERY_SOC          = 0x0B09, /* uint16 PERCENT */
FAB_DP_BATTERY_POWER        = 0x0B0A, /* int32 W - negative = charging */
FAB_DP_BATTERY_MODE         = 0x0B0B, /* enum: 0 auto 1 charge 2 discharge 3 hold */
FAB_DP_GRID_POWER           = 0x0B0C, /* int32 W - negative = exporting */
FAB_DP_GENERATOR_STATE      = 0x0B0D, /* enum: 0 off 1 starting 2 running 3 fault */

/* ==================================================================
 * 0x0Cxx  INPUT DEVICES
 * ================================================================== */
FAB_DP_BUTTON_EVENT         = 0x0C00, /* uint8 button + enum: 0 press 1 release
                                         2 hold 3 double 4 triple */
FAB_DP_ROTARY_POSITION      = 0x0C01, /* uint16 PERCENT absolute */
FAB_DP_ROTARY_DETENT        = 0x0C02, /* int8 clicks since last report */
FAB_DP_SLIDER               = 0x0C03, /* uint16 PERCENT */
FAB_DP_TOUCH_XY             = 0x0C04, /* uint16 x, uint16 y normalised */
FAB_DP_GESTURE              = 0x0C05, /* enum: 0 none 1 swipe_l 2 swipe_r
                                         3 swipe_u 4 swipe_d 5 wave 6 approach */
FAB_DP_KEYPAD_CODE          = 0x0C06, /* UTF-8 digits */
FAB_DP_REMOTE_KEY           = 0x0C07, /* uint16 key code */
FAB_DP_SCENE_TRIGGER        = 0x0C08, /* uint16 scene id */

/* ==================================================================
 * 0x0Dxx  WELLBEING AND SPECIALTY
 * ================================================================== */
FAB_DP_SLEEP_STATE          = 0x0D00, /* enum: 0 awake 1 light 2 deep 3 rem */
FAB_DP_HEART_RATE           = 0x0D01, /* uint8 bpm */
FAB_DP_BED_OCCUPIED         = 0x0D02, /* uint8 0|1 */
FAB_DP_WEIGHT               = 0x0D03, /* uint32 grams */
FAB_DP_MEDICATION_DUE       = 0x0D04, /* uint16 schedule id */
FAB_DP_AIR_PURIFIER_SPEED   = 0x0D05, /* uint16 PERCENT */
FAB_DP_HUMIDIFIER_OUTPUT    = 0x0D06, /* uint16 PERCENT */
FAB_DP_GREENHOUSE_LIGHT_HRS = 0x0D07, /* uint16 minutes today */
FAB_DP_GEIGER_CPM           = 0x0D08, /* uint16 counts per minute */
FAB_DP_SEISMIC_MAGNITUDE    = 0x0D09, /* uint16 x100 */
FAB_DP_TELESCOPE_SLEW       = 0x0D0A, /* int32 az x1000, int32 alt x1000 */
FAB_DP_DARKROOM_SAFE        = 0x0D0B, /* uint8 0|1 - inhibits white light */
FAB_DP_CELLAR_HUMIDITY_TGT  = 0x0D0C, /* uint16 PERCENT */
FAB_DP_BEEHIVE_WEIGHT       = 0x0D0D, /* uint32 grams */
FAB_DP_CHICKEN_DOOR         = 0x0D0E, /* enum: 0 closed 1 open 2 auto_sun */

/* ==================================================================
 * 0x0Exx  SYSTEM AND DIAGNOSTICS - every node emits these
 * ================================================================== */
FAB_DP_SYS_UPTIME           = 0x0E00, /* uint32 seconds */
FAB_DP_SYS_FREE_HEAP        = 0x0E01, /* uint32 bytes */
FAB_DP_SYS_MIN_HEAP         = 0x0E02, /* uint32 bytes - the number that matters */
FAB_DP_SYS_RSSI             = 0x0E03, /* int8 dBm */
FAB_DP_SYS_LINK_QUALITY     = 0x0E04, /* uint8 0..255 */
FAB_DP_SYS_TX_FRAMES        = 0x0E05, /* uint32 */
FAB_DP_SYS_RX_FRAMES        = 0x0E06, /* uint32 */
FAB_DP_SYS_DROPPED          = 0x0E07, /* uint32 queue overflow count */
FAB_DP_SYS_RETRIES          = 0x0E08, /* uint32 */
FAB_DP_SYS_HOP_COUNT        = 0x0E09, /* uint8 to leader */
FAB_DP_SYS_CLOCK_OFFSET     = 0x0E0A, /* int32 us from mesh time */
FAB_DP_SYS_CLOCK_SKEW       = 0x0E0B, /* int32 ppb */
FAB_DP_SYS_TEMP             = 0x0E0C, /* int16 TEMP - die temperature */
FAB_DP_SYS_BATTERY          = 0x0E0D, /* uint16 PERCENT */
FAB_DP_SYS_FW_VERSION       = 0x0E0E, /* uint32 packed major.minor.patch */
FAB_DP_SYS_REBOOT           = 0x0E0F, /* uint8 1 = reboot now */
FAB_DP_SYS_IDENTIFY         = 0x0E10, /* TIME_MS - blink LED to locate physically */
FAB_DP_SYS_FACTORY_RESET    = 0x0E11, /* uint32 magic - must match to act */

/* ==================================================================
 * 0x10xx  MOTION - SERVOS - ACTUATORS
 *
 * All positions are ABSOLUTE TARGETS, never step deltas - a lost ACK
 * followed by a retransmit must not move the axis twice.
 * ================================================================== */
FAB_DP_SERVO_ANGLE          = 0x1000, /* uint8 id + int16 degrees x10 */
FAB_DP_SERVO_PULSE          = 0x1001, /* uint8 id + uint16 us - raw PWM */
FAB_DP_SERVO_SPEED          = 0x1002, /* uint8 id + uint16 deg/s */
FAB_DP_SERVO_TORQUE_LIMIT   = 0x1003, /* uint8 id + uint16 PERCENT */
FAB_DP_SERVO_ENABLE         = 0x1004, /* uint8 id + uint8 0|1 (0 = free-wheel) */
FAB_DP_SERVO_LIMITS         = 0x1005, /* uint8 id + int16 min, int16 max deg x10 */
FAB_DP_SERVO_LOAD           = 0x1006, /* uint8 id + uint16 PERCENT - reported */
FAB_DP_SERVO_TEMP           = 0x1007, /* uint8 id + int16 TEMP */

FAB_DP_STEPPER_POSITION     = 0x1008, /* uint8 id + int32 ABSOLUTE steps */
FAB_DP_STEPPER_SPEED        = 0x1009, /* uint8 id + uint32 steps/s */
FAB_DP_STEPPER_ACCEL        = 0x100A, /* uint8 id + uint32 steps/s^2 */
FAB_DP_STEPPER_HOME         = 0x100B, /* uint8 id + uint8 1 = seek home */
FAB_DP_STEPPER_HOMED        = 0x100C, /* uint8 id + uint8 0|1 - reported */

FAB_DP_MOTOR_SPEED          = 0x100D, /* uint8 id + int16 PERCENT, SIGNED */
FAB_DP_MOTOR_BRAKE          = 0x100E, /* uint8 id + uint8 0|1 */
FAB_DP_MOTOR_CURRENT        = 0x100F, /* uint8 id + uint16 mA - reported */
FAB_DP_ENCODER_POSITION     = 0x1010, /* uint8 id + int32 counts */
FAB_DP_ENCODER_VELOCITY     = 0x1011, /* uint8 id + int32 counts/s */

FAB_DP_LINEAR_POSITION      = 0x1012, /* uint8 id + uint16 PERCENT */
FAB_DP_PAN_ANGLE            = 0x1013, /* int16 degrees x10 */
FAB_DP_TILT_ANGLE           = 0x1014, /* int16 degrees x10 */
FAB_DP_ZOOM_LEVEL           = 0x1015, /* uint16 PERCENT */
FAB_DP_FOCUS                = 0x1016, /* uint16 PERCENT, 0xFFFF = auto */
FAB_DP_AXIS_ESTOP           = 0x1017, /* uint8 1 = emergency stop, all axes */
FAB_DP_AXIS_FAULT           = 0x1018, /* uint8 id + uint8 fault code */

/* ==================================================================
 * 0x11xx  ROBOTICS
 * ================================================================== */
FAB_DP_ROBOT_MODE           = 0x1100, /* enum: 0 idle 1 manual 2 auto 3 docking
                                         4 charging 5 error 6 estop */
FAB_DP_ROBOT_VELOCITY       = 0x1101, /* int16 linear mm/s, int16 angular mrad/s */
FAB_DP_ROBOT_STOP           = 0x1102, /* uint8 1 = halt now */
FAB_DP_ROBOT_POSE           = 0x1103, /* int32 x mm, int32 y mm, int16 theta mrad */
FAB_DP_ROBOT_GOTO           = 0x1104, /* int32 x mm, int32 y mm, int16 theta */
FAB_DP_ROBOT_WAYPOINT       = 0x1105, /* uint16 waypoint id */
FAB_DP_ROBOT_PATH_PROGRESS  = 0x1106, /* uint16 PERCENT */
FAB_DP_ROBOT_DOCK           = 0x1107, /* uint8 1 = return to dock */
FAB_DP_ROBOT_BUMPER         = 0x1108, /* uint8 bitmask of contacts */
FAB_DP_ROBOT_CLIFF          = 0x1109, /* uint8 bitmask of cliff sensors */
FAB_DP_ROBOT_RANGE          = 0x110A, /* uint8 sensor id + uint16 mm */
FAB_DP_ROBOT_LIDAR_SCAN     = 0x110B, /* uint16[] mm by angle, FAB_DPF_ARRAY */
FAB_DP_ROBOT_IMU            = 0x110C, /* int16 ax,ay,az,gx,gy,gz */
FAB_DP_ROBOT_ARM_JOINT      = 0x110D, /* uint8 joint + int16 degrees x10 */
FAB_DP_ROBOT_ARM_POSE       = 0x110E, /* int16[] all joints, FAB_DPF_ARRAY */
FAB_DP_ROBOT_GRIPPER        = 0x110F, /* uint16 PERCENT (0 closed) */
FAB_DP_ROBOT_GRIPPER_FORCE  = 0x1110, /* uint16 PERCENT limit */
FAB_DP_ROBOT_PAYLOAD        = 0x1111, /* uint32 grams detected */
FAB_DP_ROBOT_TASK           = 0x1112, /* uint16 task id */
FAB_DP_ROBOT_TASK_STATE     = 0x1113, /* enum: 0 queued 1 running 2 done 3 failed */
FAB_DP_ROBOT_MAP_ID         = 0x1114, /* uint16 active map */
FAB_DP_ROBOT_ZONE_FORBID    = 0x1115, /* uint16 zone id + uint8 0|1 */

/* ==================================================================
 * 0x12xx  IMAGES AND BLOBS
 *
 * Images do NOT fit in a datapoint - a 100 KB JPEG is not a frame.
 * The datapoint is a HANDLE; the bytes move as a BULK-class transfer.
 * Only thumbnails travel inline, and only if under ~2 KB.
 * ================================================================== */
FAB_DP_IMAGE_AVAILABLE      = 0x1200, /* uint32 blob, uint32 bytes, uint8 fmt,
                                         uint16 w, uint16 h, EPOCH taken */
FAB_DP_IMAGE_REQUEST        = 0x1201, /* uint32 blob + uint16 max_w, uint16 max_h
                                         (0,0 = original) */
FAB_DP_IMAGE_CHUNK          = 0x1202, /* uint32 blob, uint32 offset, bytes
                                         - BULK class, never STREAM */
FAB_DP_IMAGE_COMPLETE       = 0x1203, /* uint32 blob + uint32 crc */
FAB_DP_IMAGE_THUMB          = 0x1204, /* inline JPEG, <2 KB, one frame */
FAB_DP_IMAGE_FORMAT         = 0x1205, /* enum: 0 jpeg 1 png 2 rgb565 3 gray8
                                         4 h264_key 5 webp */
FAB_DP_IMAGE_ROI            = 0x1206, /* uint16 x,y,w,h - crop before send */
FAB_DP_BLOB_ABORT           = 0x1207, /* uint32 blob - cancel a transfer */
FAB_DP_BLOB_PROGRESS        = 0x1208, /* uint32 blob + uint16 PERCENT */

FAB_DP_DISPLAY_BITMAP       = 0x1209, /* uint16 x,y,w,h + packed pixels */
FAB_DP_DISPLAY_CLEAR        = 0x120A, /* uint8 page */
FAB_DP_QR_RENDER            = 0x120B, /* UTF-8 payload to encode */
FAB_DP_ICON_SET             = 0x120C, /* uint16 slot + uint16 icon id */


/* ==================================================================
 * 0x0Fxx  SCREENS AND WIDGETS
 *
 * A screen is a node whose INPUT PORTS are widget slots. The user wires
 * a datapoint to a slot in the flow manager exactly like any other
 * connection - no new concept, no per-screen config file.
 *
 * Values stream as datapoints. Presentation metadata is STATIC per port
 * and fetched once via fab_port_desc_t (below), never per frame.
 * ================================================================== */
FAB_DP_SCREEN_BRIGHTNESS    = 0x0F00, /* uint16 PERCENT backlight */
FAB_DP_SCREEN_PAGE          = 0x0F01, /* uint8 page id */
FAB_DP_SCREEN_SLEEP         = 0x0F02, /* uint8 0=wake 1=sleep */
FAB_DP_SCREEN_TIMEOUT       = 0x0F03, /* TIME_MS idle before sleep */
FAB_DP_SCREEN_NIGHT_MODE    = 0x0F04, /* uint8 0|1 - dim, red shift */
FAB_DP_SCREEN_ORIENTATION   = 0x0F05, /* enum: 0 up 1 right 2 down 3 left */
FAB_DP_SCREEN_NOTIFY        = 0x0F06, /* UTF-8 - transient toast */
FAB_DP_SCREEN_ALERT         = 0x0F07, /* UTF-8 - modal, needs dismissal */
FAB_DP_SCREEN_ALERT_ACK     = 0x0F08, /* uint16 alert id - user dismissed it */
FAB_DP_SCREEN_TOUCH_EVENT   = 0x0F09, /* uint8 slot + enum tap/hold/swipe */
FAB_DP_SCREEN_HAPTIC        = 0x0F0A, /* uint8 pattern id */

FAB_DP_WIDGET_VALUE         = 0x0F10, /* uint8 slot + embedded fab_dp_t */
FAB_DP_WIDGET_VISIBLE       = 0x0F11, /* uint8 slot + uint8 0|1 */
FAB_DP_WIDGET_ENABLED       = 0x0F12, /* uint8 slot + uint8 0|1 (greyed out) */
FAB_DP_WIDGET_LABEL         = 0x0F13, /* uint8 slot + UTF-8 - runtime override */
FAB_DP_WIDGET_COLOR         = 0x0F14, /* uint8 slot + uint8 r,g,b */
FAB_DP_WIDGET_BADGE         = 0x0F15, /* uint8 slot + uint16 count */
FAB_DP_WIDGET_PROGRESS      = 0x0F16, /* uint8 slot + uint16 PERCENT */
FAB_DP_WIDGET_HISTORY       = 0x0F17, /* uint8 slot + int16[] - sparkline data */
FAB_DP_WIDGET_STATE         = 0x0F18, /* uint8 slot + enum: 0 ok 1 warn 2 alarm
                                         3 stale 4 offline - drives colour */

} fab_dp_id_t;

/* ------------------------------------------------------------------
 * Widget hints. A screen picks a default from the datapoint type; this
 * overrides it. FAB_W_AUTO means "you decide".
 * ------------------------------------------------------------------ */
typedef enum {
    FAB_W_AUTO = 0,
    FAB_W_TOGGLE,          /* bool */
    FAB_W_BUTTON,          /* momentary, emits on press */
    FAB_W_SLIDER_H,
    FAB_W_SLIDER_V,
    FAB_W_DIAL,            /* rotary */
    FAB_W_GAUGE,           /* read-only arc */
    FAB_W_BAR,             /* read-only linear */
    FAB_W_NUMBER,          /* value + unit */
    FAB_W_TEXT,
    FAB_W_ICON,            /* icon whose colour tracks WIDGET_STATE */
    FAB_W_BADGE,
    FAB_W_DROPDOWN,        /* enum with labels */
    FAB_W_SEGMENTED,       /* enum, few options, shown inline */
    FAB_W_COLOR_WHEEL,
    FAB_W_COLOR_TEMP,      /* warm-cool strip */
    FAB_W_THERMOSTAT,      /* compound: current + setpoint + mode */
    FAB_W_COVER,           /* compound: position + tilt + up/stop/down */
    FAB_W_MEDIA,           /* compound: transport + volume + track */
    FAB_W_SPARKLINE,
    FAB_W_CHART,
    FAB_W_CAMERA,
    FAB_W_LIST,
    FAB_W_KEYPAD,
} fab_widget_t;

/* ------------------------------------------------------------------
 * Port descriptor - the presentation metadata datapoints cannot carry.
 *
 * STATIC per port. Travels with device discovery, cached by every
 * screen, NEVER sent per frame. This is what makes "5..30 degC on a
 * radiator, 50..250 on an oven" work with one datapoint id.
 * ------------------------------------------------------------------ */
typedef struct __attribute__((packed)) {
    uint16_t dp_id;            /* which datapoint this port carries */
    uint8_t  dir;              /* fab_dp_dir_t */
    uint8_t  widget;           /* fab_widget_t hint */

    int32_t  min;              /* input range - ignored for read-only */
    int32_t  max;
    int32_t  step;

    uint16_t icon;             /* icon id from the shared set */
    uint8_t  precision;        /* decimals to display */
    uint8_t  enum_count;       /* 0 unless the value is an enum */

    /* thresholds drive FAB_DP_WIDGET_STATE colouring without app logic */
    int32_t  warn_low, warn_high;
    int32_t  alarm_low, alarm_high;

    char     name[24];         /* "Kitchen setpoint" */
    char     unit[8];          /* "degC", "%", "W", "lux" */
    /* enum_count x NUL-separated UTF-8 labels follow, in wire order */
} fab_port_desc_t;

/* A screen advertises how many slots it has and what each can render,
 * so the flow editor greys out impossible wiring at design time. */
typedef struct __attribute__((packed)) {
    uint8_t  slot_count;
    uint8_t  page_count;
    uint16_t width_px;
    uint16_t height_px;
    uint8_t  color_depth;      /* 1 = mono, 16 = RGB565, 24 = RGB888 */
    uint8_t  touch;            /* 0 none, 1 single, 2 multi */
    uint32_t widget_mask;      /* which fab_widget_t it can render */
} fab_screen_caps_t;

/* ------------------------------------------------------------------
 * Direction hints for the flow editor. A device's dp_in / dp_out
 * bitmasks say what it accepts and emits; these say what makes sense
 * in general, so the editor can grey out nonsense wiring early.
 * ------------------------------------------------------------------ */
typedef enum {
    FAB_DPDIR_IN   = 1 << 0,   /* SET is valid    (an app can write it) */
    FAB_DPDIR_OUT  = 1 << 1,   /* REPORT is valid (a device can emit it) */
    FAB_DPDIR_GET  = 1 << 2,   /* GET is valid    (readable on demand) */
    FAB_DPDIR_SUB  = 1 << 3,   /* SUBSCRIBE is valid */
    FAB_DPDIR_BOTH = FAB_DPDIR_IN | FAB_DPDIR_OUT | FAB_DPDIR_GET | FAB_DPDIR_SUB,
} fab_dp_dir_t;

/* Examples: DOORBELL      = OUT only        (cannot be commanded)
 *           SYS_REBOOT    = IN only         (nothing to read back)
 *           LIGHT_SWITCH  = BOTH            (set, read, subscribe)
 *           IMAGE_CHUNK   = OUT | GET       (never subscribed - too large) */

/* Lookup helpers - implemented in fab_datapoints.c from a static table. */
const char   *fab_dp_name(uint16_t id);
uint8_t       fab_dp_dir(uint16_t id);
uint8_t       fab_dp_expected_len(uint16_t id);   /* 0 = variable */
const char   *fab_dp_unit(uint16_t id);           /* for the UI */
int           fab_dp_validate(const fab_dp_t *dp); /* len + range sanity */

#ifdef __cplusplus
}
#endif
