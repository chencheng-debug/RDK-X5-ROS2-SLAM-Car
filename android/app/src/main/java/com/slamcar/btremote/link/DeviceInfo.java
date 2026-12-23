package com.slamcar.btremote.link;

import org.json.JSONException;
import org.json.JSONObject;

/**
 * 设备列表中的一项。字段与前端 bridge.js 模拟数据一致：
 * { name, address, bonded }
 */
public final class DeviceInfo {

    public final String name;
    public final String address;
    public final boolean bonded;

    public DeviceInfo(String name, String address, boolean bonded) {
        this.name = name == null ? "" : name;
        this.address = address == null ? "" : address;
        this.bonded = bonded;
    }

    public static DeviceInfo fromJson(JSONObject json) {
        if (json == null) {
            return null;
        }
        return new DeviceInfo(
                json.optString("name", ""),
                json.optString("address", ""),
                json.optBoolean("bonded", false));
    }

    public JSONObject toJson() throws JSONException {
        JSONObject json = new JSONObject();
        json.put("name", name);
        json.put("address", address);
        json.put("bonded", bonded);
        return json;
    }
}
