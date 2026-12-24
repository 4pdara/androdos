// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.nio.charset.StandardCharsets;

/**
 * Pipes to the engine for one thing the app uses often (notifications, the
 * clipboard), made on a request of the desktop pipe ({@link HostDesktop},
 * engine/src/app_channel.h), so that a dialog there never holds them up. One
 * message is sent, one comes back; the engine's own events come on a third pipe.
 */
final class HostChannel {
    private final long requests;
    private final long answers;
    private final long events;

    private HostChannel(long requests, long answers, long events) {
        this.requests = requests;
        this.answers = answers;
        this.events = events;
    }

    static native boolean send(long pipe, byte[] message);

    /** Waits; null when the pipe ended. */
    static native byte[] receive(long pipe);

    /** What the engine made for this request line, or null. */
    static HostChannel open(String line) {
        String[] parts = HostDesktop.available() ? HostDesktop.ask(line).split(" ") : new String[0];
        if (parts.length < 3 || !"handles".equals(parts[0])) {
            return null;
        }
        return new HostChannel(Long.parseLong(parts[1]), Long.parseLong(parts[2]), parts.length > 3 ? Long.parseLong(parts[3]) : 0);
    }

    /** For native code that goes on with the two pipes alone (HostProxy). */
    long requestPipe() {
        return requests;
    }

    long answerPipe() {
        return answers;
    }

    /** The engine's answer; "failed" when there is none. */
    String exchange(byte[]... message) {
        byte[] answer = exchangeBytes(message);
        return answer == null ? "failed" : new String(answer, StandardCharsets.UTF_8);
    }

    /** The engine's answer as it came; null when there is none. */
    synchronized byte[] exchangeBytes(byte[]... message) {
        int length = 0;
        for (byte[] part : message) {
            length += part.length;
        }
        byte[] whole = new byte[length];
        int at = 0;
        for (byte[] part : message) {
            System.arraycopy(part, 0, whole, at, part.length);
            at += part.length;
        }
        return send(requests, whole) ? receive(answers) : null;
    }

    static byte[] bytes(String text) {
        return text.getBytes(StandardCharsets.UTF_8);
    }

    /** The engine's next event; null when no more will come. */
    String event() {
        byte[] event = events == 0 ? null : receive(events);
        return event == null ? null : new String(event, StandardCharsets.UTF_8);
    }
}
