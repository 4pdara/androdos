// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.input.IInputDevicesChangedListener;
import android.hardware.input.IInputManager;
import android.os.Binder;
import android.os.IBinder;
import android.view.InputDevice;
import android.view.KeyCharacterMap;

/**
 * Host side of {@code IInputManager} ({@code input}). AndroDos has one input
 * device the app can ask about: the virtual keyboard (id -1), a full keyboard
 * with the original Virtual.kcm map (HostKeyboard), which is the device of the
 * key events the Windows window sends. Pointer input from the window carries
 * no device the app queries. Device changes do not happen; listeners are
 * recorded. Other calls keep the AIDL default results.
 */
final class HostInputManager extends IInputManager.Default {
    static final String DESCRIPTOR = "android.hardware.input.IInputManager";
    private final Binder binder = new Binder(DESCRIPTOR);
    private InputDevice keyboard;

    HostInputManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private synchronized InputDevice keyboard() {
        if (keyboard == null) {
            keyboard = new InputDevice.Builder()
                    .setId(KeyCharacterMap.VIRTUAL_KEYBOARD)
                    .setName("Virtual")
                    .setDescriptor("androdos-virtual-keyboard")
                    .setSources(InputDevice.SOURCE_KEYBOARD)
                    .setKeyboardType(InputDevice.KEYBOARD_TYPE_ALPHABETIC)
                    .setKeyCharacterMap(HostKeyboard.virtualKeyboard())
                    .setEnabled(true)
                    .build();
        }
        return keyboard;
    }

    @Override
    public InputDevice getInputDevice(int deviceId) {
        HostLog.record("input.getInputDevice " + deviceId);
        return deviceId == KeyCharacterMap.VIRTUAL_KEYBOARD ? keyboard() : null;
    }

    @Override
    public int[] getInputDeviceIds() {
        return new int[] {KeyCharacterMap.VIRTUAL_KEYBOARD};
    }

    @Override
    public void registerInputDevicesChangedListener(IInputDevicesChangedListener listener) {
        HostLog.record("input.registerInputDevicesChangedListener");
    }

    @Override
    public boolean hasKeys(int deviceId, int sourceMask, int[] keyCodes, boolean[] keyExists) {
        // The virtual keyboard has every key its map describes.
        KeyCharacterMap map = HostKeyboard.virtualKeyboard();
        boolean any = false;
        for (int i = 0; i < keyCodes.length && i < keyExists.length; i++) {
            keyExists[i] = map.getDisplayLabel(keyCodes[i]) != 0 || map.get(keyCodes[i], 0) != 0;
            any |= keyExists[i];
        }
        return any;
    }

    @Override
    public int isInTabletMode() {
        return 0;  // SWITCH_STATE_OFF: a desktop
    }
}
