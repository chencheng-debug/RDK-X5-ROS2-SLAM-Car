package com.slamcar.btremote.link;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;

import org.junit.Test;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

public class GattProfileTest {

    private static GattProfile.Characteristic ch(String uuid, boolean w, boolean n) {
        return new GattProfile.Characteristic(uuid, w, n);
    }

    @Test
    public void detectsNordicUart() {
        List<GattProfile.Service> services = Collections.singletonList(
                new GattProfile.Service(GattProfile.NORDIC_SERVICE, Arrays.asList(
                        ch(GattProfile.NORDIC_WRITE, true, false),
                        ch(GattProfile.NORDIC_NOTIFY, false, true))));

        GattProfile profile = GattProfile.detect(services);
        assertEquals("Nordic UART", profile.name);
        assertEquals(GattProfile.NORDIC_WRITE, profile.writeCharUuid);
        assertEquals(GattProfile.NORDIC_NOTIFY, profile.notifyCharUuid);
    }

    @Test
    public void detectsHm10SingleCharacteristic() {
        // HM-10 用同一个 FFE1 既写又通知，这是最容易写错的分支
        List<GattProfile.Service> services = Collections.singletonList(
                new GattProfile.Service(GattProfile.HM10_SERVICE, Collections.singletonList(
                        ch(GattProfile.HM10_CHAR, true, true))));

        GattProfile profile = GattProfile.detect(services);
        assertEquals("HM-10 UART", profile.name);
        assertEquals(GattProfile.HM10_CHAR, profile.writeCharUuid);
        assertEquals(GattProfile.HM10_CHAR, profile.notifyCharUuid);
    }

    @Test
    public void fallsBackToGenericService() {
        List<GattProfile.Service> services = Collections.singletonList(
                new GattProfile.Service("0000abcd-0000-1000-8000-00805f9b34fb", Arrays.asList(
                        ch("0000ab01-0000-1000-8000-00805f9b34fb", false, true),
                        ch("0000ab02-0000-1000-8000-00805f9b34fb", true, false))));

        GattProfile profile = GattProfile.detect(services);
        assertEquals("generic UART", profile.name);
        assertEquals("0000ab02-0000-1000-8000-00805f9b34fb", profile.writeCharUuid);
        assertEquals("0000ab01-0000-1000-8000-00805f9b34fb", profile.notifyCharUuid);
    }

    @Test
    public void nordicWinsOverGeneric() {
        List<GattProfile.Service> services = new ArrayList<>();
        services.add(new GattProfile.Service("0000abcd-0000-1000-8000-00805f9b34fb", Arrays.asList(
                ch("0000ab01-0000-1000-8000-00805f9b34fb", true, true))));
        services.add(new GattProfile.Service(GattProfile.NORDIC_SERVICE, Arrays.asList(
                ch(GattProfile.NORDIC_WRITE, true, false),
                ch(GattProfile.NORDIC_NOTIFY, false, true))));

        assertEquals("Nordic UART", GattProfile.detect(services).name);
    }

    @Test
    public void returnsNullWhenOnlyWritable() {
        List<GattProfile.Service> services = Collections.singletonList(
                new GattProfile.Service("0000abcd-0000-1000-8000-00805f9b34fb",
                        Collections.singletonList(
                                ch("0000ab02-0000-1000-8000-00805f9b34fb", true, false))));

        assertNull(GattProfile.detect(services));
    }

    @Test
    public void returnsNullWhenNoServices() {
        assertNull(GattProfile.detect(null));
        assertNull(GattProfile.detect(Collections.emptyList()));
    }

    @Test
    public void uuidMatchingIsCaseInsensitive() {
        List<GattProfile.Service> services = Collections.singletonList(
                new GattProfile.Service(GattProfile.NORDIC_SERVICE.toUpperCase(), Arrays.asList(
                        ch(GattProfile.NORDIC_WRITE.toUpperCase(), true, false),
                        ch(GattProfile.NORDIC_NOTIFY.toUpperCase(), false, true))));

        assertEquals("Nordic UART", GattProfile.detect(services).name);
    }
}
