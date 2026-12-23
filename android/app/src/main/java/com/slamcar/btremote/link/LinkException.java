package com.slamcar.btremote.link;

/** 链路层失败的统一异常，消息直接回给前端展示。 */
public final class LinkException extends Exception {

    public LinkException(String message) {
        super(message);
    }

    public LinkException(String message, Throwable cause) {
        super(message, cause);
    }
}
