// Official UIFlow 2.0 product thumbnails for M5Stack Units and Chain modules.
// Assets are stored locally under public/devices/ so they work offline on the Hub AP.

export const UNIT_IMAGES: Record<string, string> = {
  "m5.unit.env3": "/devices/unit/unit_env.jpg",
  "m5.unit.env2": "/devices/unit/unit_env.jpg",
  "m5.unit.sht30": "/devices/unit/unit_env.jpg",
  "m5.unit.sht4x": "/devices/unit/unit_env.jpg",
  "m5.unit.aht20": "/devices/unit/unit_env.jpg",
  "m5.unit.envpro": "/devices/unit/unit_env_pro.jpg",
  "m5.unit.relay": "/devices/unit/unit_4relay.jpg",
  "m5.unit.bmp280": "/devices/unit/unit_bps.jpg",
  "m5.unit.bh1750": "/devices/unit/unit_dlight.jpg",
  "m5.unit.scd40": "/devices/unit/unit_co2.jpg",
  "m5.unit.sgp30": "/devices/unit/unit_tvoc.jpg",
  "m5.unit.8angle": "/devices/unit/unit_8angle.jpg",
  "m5.unit.8encoder": "/devices/unit/unit_8encoder.jpg",
  "m5.unit.4relay": "/devices/unit/unit_4relay.jpg",
  "m5.unit.pahub": "/devices/unit/unit_pahub.jpg",
  "m5.unit.ads1115": "/devices/unit/unit_adc.jpg",
  "m5.unit.bm8563": "/devices/unit/unit_rtc.jpg",
  "port.chain": "/devices/chain/unit_chain_bus.jpg",
};

export interface ChainCatalogItem {
  type: number;
  name: string;
  image: string;
}

export const CHAIN_CATALOG: ChainCatalogItem[] = [
  { type: 0x0001, name: "Chain Encoder", image: "/devices/chain/chain_encoder.jpg" },
  { type: 0x0002, name: "Chain Angle", image: "/devices/chain/chain_angle.jpg" },
  { type: 0x0003, name: "Chain Key", image: "/devices/chain/chain_key.jpg" },
  { type: 0x0004, name: "Chain Joystick", image: "/devices/chain/chain_joystick.jpg" },
  { type: 0x0005, name: "Chain ToF", image: "/devices/chain/chain_tof.jpg" },
  { type: 0x0006, name: "Unit Chain Bus", image: "/devices/chain/unit_chain_bus.jpg" },
  { type: 0x0007, name: "Chain Switch", image: "/devices/chain/chain_switch.jpg" },
  { type: 0x0008, name: "Chain Pedal", image: "/devices/chain/chain_pedal.jpg" },
  { type: 0x0009, name: "Chain PIR", image: "/devices/chain/chain_pir.jpg" },
  { type: 0x000a, name: "Chain MIC", image: "/devices/chain/chain_mic.jpg" },
  { type: 0x000b, name: "Chain Buzzer", image: "/devices/chain/chain_buzzer.jpg" },
  { type: 0x000c, name: "Unit 8Servos2 Chain", image: "/devices/chain/chain_8servos2.jpg" },
  { type: 0x000d, name: "Chain Mono", image: "/devices/chain/chain_mono.jpg" },
  { type: 0x000e, name: "Chain RGB", image: "/devices/chain/chain_rgb.jpg" },
  { type: 0x000f, name: "Chain ENV", image: "/devices/chain/chain_env.jpg" },
  { type: 0x0010, name: "Chain IMU", image: "/devices/chain/chain_imu.jpg" },
  { type: 0x0011, name: "Chain DLight", image: "/devices/chain/chain_dlight.jpg" },
];

const CHAIN_IMAGE_BY_TYPE: Record<number, string> = Object.fromEntries(
  CHAIN_CATALOG.map((item) => [item.type, item.image]),
);

export function unitImage(deviceId?: string): string | undefined {
  if (!deviceId) return undefined;
  return UNIT_IMAGES[deviceId];
}

export function chainImage(type?: number, name?: string): string {
  if (type !== undefined && CHAIN_IMAGE_BY_TYPE[type]) {
    return CHAIN_IMAGE_BY_TYPE[type];
  }
  if (name) {
    const lower = name.toLowerCase();
    const matched = CHAIN_CATALOG.find((item) => lower.includes(item.name.toLowerCase().replace(/^chain\s+/i, "")));
    if (matched) return matched.image;
  }
  return "/devices/chain/unit_chain_bus.jpg";
}
