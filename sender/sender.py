"""A user-driven Tkinter sender for the AsciiDrop BLE keyboard stick."""

from __future__ import annotations

import asyncio
import secrets
import threading
import tkinter as tk
from tkinter import messagebox, ttk

from bleak import BleakClient, BleakScanner

from keychain import get_token, save_token
from protocol import (
    CMD_CANCEL,
    CMD_REPEAT,
    CMD_TYPE,
    CONTROL_UUID,
    SERVICE_UUID,
    STATUS_UUID,
    TEXT_UUID,
    build_auth,
    build_begin,
    build_claim,
    build_persistence,
    format_status,
    iter_text_chunks,
    parse_pairing_code,
    validate_ascii_text,
)

APP_NAME = "AsciiDrop Sender"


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
        self.pairing_code = tk.StringVar()
        self.bluetooth = BluetoothLoop()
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
        ttk.Button(device_row, text="Claim selected", command=self.claim_selected).grid(row=0, column=2, padx=(8, 0))

        self.device_list = tk.Listbox(self, height=5, exportselection=False)
        self.device_list.grid(row=1, column=0, sticky="ew", pady=(0, 12))

        pairing_row = ttk.Frame(self)
        pairing_row.grid(row=2, column=0, sticky="ew", pady=(0, 12))
        ttk.Label(pairing_row, text="Four-digit code shown on stick").grid(row=0, column=0, sticky="w")
        ttk.Entry(pairing_row, textvariable=self.pairing_code, width=7).grid(row=0, column=1, padx=(8, 0))

        ttk.Label(self, text="Text to type (ASCII in V1)").grid(row=3, column=0, sticky="nw")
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
        def completed(future) -> None:
            try:
                result = future.result()
            except Exception as error:  # Bluetooth errors are presented to the person, not swallowed.
                message = str(error)
                self.root.after(0, lambda: messagebox.showerror(APP_NAME, message))
                self.root.after(0, lambda: self.status.set("Action failed."))
                return
            if on_success:
                self.root.after(0, lambda: on_success(result))

        self.bluetooth.submit(operation).add_done_callback(completed)

    def _status_notification(self, _sender: int, payload: bytearray) -> None:
        self.root.after(0, lambda: self.status.set(format_status(payload)))

    async def _with_authenticated_client(self, device, action) -> None:
        token = get_token(device.address)
        if not token:
            raise ValueError("This Mac has not claimed that stick yet. Press Claim selected first.")

        async with BleakClient(device) as client:
            await client.start_notify(STATUS_UUID, self._status_notification)
            await client.write_gatt_char(CONTROL_UUID, build_auth(token), response=True)
            await action(client)
            await asyncio.sleep(0.25)

    def scan(self) -> None:
        self.status.set("Scanning for five seconds…")

        async def operation():
            devices = await BleakScanner.discover(timeout=5.0, service_uuids=[SERVICE_UUID])
            return sorted(devices, key=lambda item: (item.name or "").lower())

        def show_devices(devices) -> None:
            self.devices = devices
            self.device_list.delete(0, tk.END)
            for device in devices:
                self.device_list.insert(tk.END, f"{device.name or 'Unnamed device'} — {device.address}")
            self.status.set("Select a stick, then claim it or send text." if devices else "No AsciiDrop sticks found.")

        self._run(operation, show_devices)

    def claim_selected(self) -> None:
        try:
            device = self._selected_device()
        except ValueError as error:
            messagebox.showwarning(APP_NAME, str(error))
            return
        try:
            code = parse_pairing_code(self.pairing_code.get())
        except ValueError as error:
            messagebox.showwarning(APP_NAME, str(error))
            return

        token = secrets.token_bytes(32)
        self.status.set("Claiming stick…")

        async def operation() -> None:
            async with BleakClient(device) as client:
                await client.start_notify(STATUS_UUID, self._status_notification)
                await client.write_gatt_char(CONTROL_UUID, build_claim(code, token), response=True)
                await asyncio.sleep(0.25)

        def save(_result) -> None:
            save_token(device.address, token)
            self.status.set("This Mac now owns the selected stick.")

        self._run(operation, save)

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
            async def send(client: BleakClient) -> None:
                if not secure:
                    await client.write_gatt_char(CONTROL_UUID, build_persistence(persist), response=True)
                await client.write_gatt_char(CONTROL_UUID, build_begin(payload, secure=secure), response=True)
                for chunk in iter_text_chunks(payload):
                    await client.write_gatt_char(TEXT_UUID, chunk, response=True)
                await client.write_gatt_char(CONTROL_UUID, bytes([CMD_TYPE]), response=True)
                await asyncio.sleep(0.5)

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
            async def send(client: BleakClient) -> None:
                await client.write_gatt_char(CONTROL_UUID, bytes([command]), response=True)
                await asyncio.sleep(0.25)

            await self._with_authenticated_client(device, send)

        self._run(operation)


def main() -> None:
    root = tk.Tk()
    SenderApp(root)
    root.mainloop()


if __name__ == "__main__":
    main()
