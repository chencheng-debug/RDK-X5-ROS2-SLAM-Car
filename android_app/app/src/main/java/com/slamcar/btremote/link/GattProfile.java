package com.slamcar.btremote.link;

import java.util.List;
import java.util.Locale;

/**
 * BLE-UART 特征发现结果。
 *
 * 市面上的 BLE 串口模块没有统一标准，但绝大多数落在三类里：
 *   1. Nordic UART Service（NUS）：6E400001，写 6E400002，通知 6E400003
 *   2. HM-10 / JDY / BT05 一类：服务 FFE0，同一个特征 FFE1 既可写又可通知
 *   3. 杂牌：同一服务里一个可写特征 + 一个可通知特征
 *
 * 纯逻辑、不依赖 Android，可直接 JUnit 测（见 GattProfileTest）。
 */
public final class GattProfile {

    public static final String NORDIC_SERVICE = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
    public static final String NORDIC_WRITE = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
    public static final String NORDIC_NOTIFY = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";

    public static final String HM10_SERVICE = "0000ffe0-0000-1000-8000-00805f9b34fb";
    public static final String HM10_CHAR = "0000ffe1-0000-1000-8000-00805f9b34fb";

    public final String name;
    public final String serviceUuid;
    public final String writeCharUuid;
    public final String notifyCharUuid;

    public GattProfile(String name, String serviceUuid, String writeCharUuid, String notifyCharUuid) {
        this.name = name;
        this.serviceUuid = normalize(serviceUuid);
        this.writeCharUuid = normalize(writeCharUuid);
        this.notifyCharUuid = normalize(notifyCharUuid);
    }

    /** 供 Android 层组装的最小服务描述。 */
    public static final class Service {
        public final String uuid;
        public final List<Characteristic> characteristics;

        public Service(String uuid, List<Characteristic> characteristics) {
            this.uuid = normalize(uuid);
            this.characteristics = characteristics;
        }
    }

    public static final class Characteristic {
        public final String uuid;
        public final boolean writable;
        public final boolean notifiable;

        public Characteristic(String uuid, boolean writable, boolean notifiable) {
            this.uuid = normalize(uuid);
            this.writable = writable;
            this.notifiable = notifiable;
        }
    }

    /**
     * 按「专用优先、通用兜底」的顺序挑一组可用的收发特征。
     * 找不到任何同时具备写与通知的服务时返回 null（调用方必须报错，不得静默降级）。
     */
    public static GattProfile detect(List<Service> services) {
        if (services == null || services.isEmpty()) {
            return null;
        }

        GattProfile nordic = match(services, NORDIC_SERVICE, NORDIC_WRITE, NORDIC_NOTIFY, "Nordic UART");
        if (nordic != null) {
            return nordic;
        }

        GattProfile hm10 = match(services, HM10_SERVICE, HM10_CHAR, HM10_CHAR, "HM-10 UART");
        if (hm10 != null) {
            return hm10;
        }

        for (Service service : services) {
            Characteristic write = firstWritable(service);
            Characteristic notify = firstNotifiable(service);
            if (write != null && notify != null) {
                return new GattProfile("generic UART", service.uuid, write.uuid, notify.uuid);
            }
        }
        return null;
    }

    private static GattProfile match(
            List<Service> services, String serviceUuid, String writeUuid, String notifyUuid, String name) {
        for (Service service : services) {
            if (!service.uuid.equals(serviceUuid)) {
                continue;
            }
            Characteristic write = find(service, writeUuid);
            Characteristic notify = find(service, notifyUuid);
            if (write != null && write.writable && notify != null && notify.notifiable) {
                return new GattProfile(name, serviceUuid, writeUuid, notifyUuid);
            }
        }
        return null;
    }

    private static Characteristic find(Service service, String uuid) {
        if (service.characteristics == null) {
            return null;
        }
        for (Characteristic characteristic : service.characteristics) {
            if (characteristic.uuid.equals(uuid)) {
                return characteristic;
            }
        }
        return null;
    }

    private static Characteristic firstWritable(Service service) {
        if (service.characteristics == null) {
            return null;
        }
        for (Characteristic characteristic : service.characteristics) {
            if (characteristic.writable) {
                return characteristic;
            }
        }
        return null;
    }

    private static Characteristic firstNotifiable(Service service) {
        if (service.characteristics == null) {
            return null;
        }
        for (Characteristic characteristic : service.characteristics) {
            if (characteristic.notifiable) {
                return characteristic;
            }
        }
        return null;
    }

    private static String normalize(String uuid) {
        return uuid == null ? "" : uuid.toLowerCase(Locale.ROOT);
    }
}
