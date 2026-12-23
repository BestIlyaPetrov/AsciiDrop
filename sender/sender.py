"""A user-driven Tkinter sender for the AsciiDrop BLE keyboard stick."""

from __future__ import annotations

import asyncio
import secrets
import threading
import tkinter as tk
from tkinter import messagebox, ttk

from bleak import BleakClient, BleakScanner
from bleak.exc import BleakGATTProtocolError, BleakGATTProtocolErrorCode

from keychain import get_token, save_token
from protocol import (
    CMD_CANCEL,
    CMD_REPEAT,
    CMD_TYPE,
    CONTROL_UUID,
    SERVICE_UUID,
    STATUS_ERROR,
    STATUS_UUID,
    TEXT_UUID,
    build_auth,
    build_begin,
    build_claim,
    build_persistence,
    format_status,
    iter_text_chunks,
    check_link,
    validate_ascii_text,
)

APP_NAME = "AsciiDrop Sender"


async def read_pairing_status(client: BleakClient) -> bytearray:
    # Keep the connection alive if the protected read races the passkey dialog.
    for delay in (0, 0.5, 1, 2, 3):
        if delay:
            await asyncio.sleep(delay)
        try:
            return await client.read_gatt_char(STATUS_UUID)
        except BleakGATTProtocolError as error:
            if error.code != BleakGATTProtocolErrorCode.INSUFFICIENT_AUTHENTICATION:
                raise
            if not client.is_connected:
                break
    raise ValueError(
        "Bluetooth authentication failed while reading the stick’s status (0x05). "
        "Quit the other sender, unplug and reconnect the stick, then hold BOOT "
        "for three seconds and release. When PAIRING OPEN appears, click Pair."
    )


class BluetoothLoop:
    """One long-lived asyncio loop for CoreBluetooth callbacks on macOS."""

    def __init__(self) -> None:
        self.loop = asyncio.new_event_loop()
        self.thread = threading.Thread(target=self._run, name="AsciiDrop Bluetooth", daemon=True)
        self.thread.start()

    def _run(self) -> None:
        asyncio.set_event_loop(self.loop)
        self.loop.run_forever()

    def submit(self, operation):
        return asyncio.run_coroutine_threadsafe(operation(), self.loop)


class SenderApp(ttk.Frame):
    def __init__(self, root: tk.Tk) -> None:
        super().__init__(root, padding=16)
        self.root = root
        self.devices = []
        self.status = tk.StringVar(value="Scan for a nearby AsciiDrop stick.")
        self.persist = tk.BooleanVar(value=False)
        self.bluetooth = BluetoothLoop()
        self.client: BleakClient | None = None
        self.device_error = None
        self.busy = False
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self._build()

    def _build(self) -> None:
        self.grid(sticky="nsew")
        self.root.title(APP_NAME)
        self.root.minsize(540, 440)
        self.root.columnconfigure(0, weight=1)
        self.root.rowconfigure(0, weight=1)
        self.columnconfigure(0, weight=1)
        self.rowconfigure(4, weight=1)

        device_row = ttk.Frame(self)
        device_row.grid(row=0, column=0, sticky="ew", pady=(0, 8))
        device_row.columnconfigure(0, weight=1)
        ttk.Label(device_row, text="Nearby sticks").grid(row=0, column=0, sticky="w")
        ttk.Button(device_row, text="Scan", command=self.scan).grid(row=0, column=1, padx=(8, 0))
        ttk.Button(device_row, text="Pair", command=self.claim_selected).grid(row=0, column=2, padx=(8, 0))

        self.device_list = tk.Listbox(self, height=5, exportselection=False)
        self.device_list.grid(row=1, column=0, sticky="ew", pady=(0, 12))

        ttk.Label(self, text="Hold BOOT for 3 seconds, click Pair, then enter the stick’s six digits in macOS.").grid(
            row=2, column=0, sticky="w", pady=(0, 12))

        ttk.Label(self, text="Text to type (ASCII)").grid(row=3, column=0, sticky="nw")
        self.text = tk.Text(self, height=10, wrap="word")
        self.text.grid(row=4, column=0, sticky="nsew", pady=(4, 8))

        actions = ttk.Frame(self)
        actions.grid(row=5, column=0, sticky="ew")
        ttk.Button(actions, text="Type", command=self.type_text).grid(row=0, column=0)
        ttk.Button(actions, text="Paste", command=self.type_clipboard).grid(row=0, column=1, padx=(8, 0))
        ttk.Button(actions, text="Secure Paste", command=lambda: self.type_clipboard(secure=True)).grid(row=0, column=2, padx=(8, 0))
        ttk.Button(actions, text="Repeat last", command=self.repeat_last).grid(row=0, column=3, padx=(8, 0))
        ttk.Button(actions, text="Stop", command=self.stop_typing).grid(row=0, column=4, padx=(8, 0))
        ttk.Checkbutton(
            actions,
            text="Remember last text after unplugging",
            variable=self.persist,
        ).grid(row=1, column=0, columnspan=5, sticky="w", pady=(8, 0))

        ttk.Separator(self).grid(row=6, column=0, sticky="ew", pady=12)
        ttk.Label(self, textvariable=self.status, wraplength=500).grid(row=7, column=0, sticky="w")

    def _selected_device(self):
        selection = self.device_list.curselection()
        if not selection:
            raise ValueError("Select a stick first.")
        return self.devices[selection[0]]

    def _run(self, operation, on_success=None) -> None:
        if self.busy:
            self.status.set("Bluetooth is busy. Try again when the current action finishes.")
            return
        self.busy = True

        def completed(future) -> None:
            self.busy = False
            try:
                result = future.result()
            except Exception as error:  # Bluetooth errors are presented to the person, not swallowed.
                message = str(error)
                if "mic failure" in message.lower():
                    message = (
                        "Bluetooth could not verify the encrypted connection (MIC failure). "
                        "Quit the other sender, reconnect the stick to USB and scan again. "
                        "If this repeats, forget AsciiDrop in macOS Bluetooth settings and pair again."
                    )
                self.status.set("Action failed.")
                messagebox.showerror(APP_NAME, message)
                return
            if on_success:
                on_success(result)

        self.bluetooth.submit(operation).add_done_callback(lambda future: self.root.after(0, completed, future))

    async def _disconnect(self) -> None:
        client, self.client = self.client, None
        if client and client.is_connected:
            await client.disconnect()

    def close(self) -> None:
        self.bluetooth.submit(self._disconnect).add_done_callback(lambda _: self.root.after(0, self.root.destroy))

    def _status_notification(self, _sender: int, payload: bytearray) -> None:
        message = format_status(payload)
        if payload and payload[0] == STATUS_ERROR:
            self.device_error = message
        self.root.after(0, self.status.set, message)

    async def _connect(self, device, *, claiming=False) -> BleakClient:
        if not claiming and self.client and self.client.is_connected and self.client.address == device.address:
            return self.client
        await self._disconnect()
        token = secrets.token_bytes(32) if claiming else get_token(device.address)
        if not token:
            raise ValueError("This Mac has not claimed that stick yet. Press Pair first.")

        client = BleakClient(device)
        try:
            await client.connect()
            read = read_pairing_status(client) if claiming else client.read_gatt_char(STATUS_UUID)
            check_link(await asyncio.wait_for(read, timeout=65), claiming=claiming)
            if claiming:
                try:
                    await client.write_gatt_char(CONTROL_UUID, build_claim(token), response=True)
                except BleakGATTProtocolError as error:
                    raise ValueError(f"The stick rejected the owner claim (0x{error.code:02X}).") from error
                save_token(device.address, token)
            else:
                await client.write_gatt_char(CONTROL_UUID, build_auth(token), response=True)
            await client.start_notify(STATUS_UUID, self._status_notification)
        except Exception:
            await client.disconnect()
            raise
        self.client = client
        return client

    async def _with_authenticated_client(self, device, action) -> None:
        client = await self._connect(device)
        self.device_error = None
        stage = "sending a command"

        async def write(step, uuid, data):
            nonlocal stage
            stage = step
            await client.write_gatt_char(uuid, data, response=True)

        try:
            await action(write)
        except BleakGATTProtocolError as error:
            # The firmware resets the transfer on a rejected command (0x0E).
            # Keep the authenticated session, but never replay the command.
            if error.code != BleakGATTProtocolErrorCode.UNLIKELY_ERROR:
                await self._disconnect()
            reason = self.device_error or error.code.name.replace("_", " ").lower()
            raise ValueError(f"Failed while {stage} (GATT 0x{error.code:02X}). {reason}") from error
        except Exception:
            await self._disconnect()
            raise

    def scan(self) -> None:
        self.status.set("Scanning for five seconds…")

        async def operation():
            await self._disconnect()
            devices = await BleakScanner.discover(timeout=5.0, service_uuids=[SERVICE_UUID])
            return sorted(devices, key=lambda item: (item.name or "").lower())

        def show_devices(devices) -> None:
            self.devices = devices
            self.device_list.delete(0, tk.END)
            for device in devices:
                self.device_list.insert(tk.END, f"{device.name or 'Unnamed device'} — {device.address}")
            self.status.set("Select a stick, then pair it or send text." if devices else "No AsciiDrop sticks found.")

        self._run(operation, show_devices)

    def claim_selected(self) -> None:
        try:
            device = self._selected_device()
        except ValueError as error:
            messagebox.showwarning(APP_NAME, str(error))
            return
        self.status.set("Enter the six-digit passkey in the macOS Bluetooth dialog.")

        async def operation() -> None:
            await self._connect(device, claiming=True)

        def paired(_result) -> None:
            self.status.set("Paired and connected. Ready to type.")

        self._run(operation, paired)

    def type_text(self) -> None:
        try:
            device = self._selected_device()
            payload = validate_ascii_text(self.text.get("1.0", "end-1c"))
            persist = self.persist.get()
        except ValueError as error:
            messagebox.showwarning(APP_NAME, str(error))
            return
        self.status.set("Sending text…")
        self._send_payload(device, payload, persist)

    def _send_payload(self, device, payload: bytes, persist: bool, *, secure: bool = False) -> None:

        async def operation() -> None:
            async def send(write) -> None:
                if not secure:
                    await write("setting text storage", CONTROL_UUID, build_persistence(persist))
                await write("starting the transfer", CONTROL_UUID, build_begin(payload, secure=secure))
                for chunk in iter_text_chunks(payload):
                    await write("sending text", TEXT_UUID, chunk)
                await write("starting the USB keyboard", CONTROL_UUID, bytes([CMD_TYPE]))

            await self._with_authenticated_client(device, send)

        self._run(operation)

    def type_clipboard(self, *, secure: bool = False) -> None:
        try:
            device = self._selected_device()
            payload = validate_ascii_text(self.root.clipboard_get())
            persist = self.persist.get()
        except (tk.TclError, ValueError) as error:
            if isinstance(error, tk.TclError):
                messagebox.showwarning(APP_NAME, "The clipboard does not contain plain text.")
            else:
                messagebox.showwarning(APP_NAME, str(error))
            return

        self.status.set("Sending clipboard text…")
        self._send_payload(device, payload, persist, secure=secure)

    def repeat_last(self) -> None:
        self._send_simple_command(CMD_REPEAT, "Asking stick to repeat its last text…")

    def stop_typing(self) -> None:
        self._send_simple_command(CMD_CANCEL, "Stopping…")

    def _send_simple_command(self, command: int, message: str) -> None:
        try:
            device = self._selected_device()
        except ValueError as error:
            messagebox.showwarning(APP_NAME, str(error))
            return
        self.status.set(message)

        async def operation() -> None:
            async def send(write) -> None:
                step = "stopping typing" if command == CMD_CANCEL else "repeating text"
                await write(step, CONTROL_UUID, bytes([command]))

            await self._with_authenticated_client(device, send)

        self._run(operation)


def main() -> None:
    root = tk.Tk()
    SenderApp(root)
    root.mainloop()


if __name__ == "__main__":
    main()
