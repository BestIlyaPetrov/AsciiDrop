import Combine
import CoreBluetooth
import Foundation
import Security

struct Stick: Identifiable {
    let id: UUID
    let name: String
}

struct ClientAlert: Identifiable {
    let id = UUID()
    let message: String
}

final class KeyRelayClient: NSObject, ObservableObject {
    @Published var sticks: [Stick] = []
    @Published var selectedID: UUID?
    @Published var status = "Scan for a nearby KeyRelay stick."
    @Published var isBusy = false
    @Published var alert: ClientAlert?

    private enum Action {
        case claim(UInt32, Data)
        case send(Data, Bool)
        case repeatLast
        case stop
    }

    private struct Frame {
        let characteristic: CBCharacteristic
        let data: Data
    }

    private var central: CBCentralManager!
    private var peripherals: [UUID: CBPeripheral] = [:]
    private var activePeripheral: CBPeripheral?
    private var action: Action?
    private var ownerToken: Data?
    private var control: CBCharacteristic?
    private var text: CBCharacteristic?
    private var frames: [Frame] = []
    private var stopRequested = false
    private var scanRequested = false
    private var scanGeneration = 0
    private var timeout: DispatchWorkItem?

    override init() {
        super.init()
        central = CBCentralManager(delegate: self, queue: .main)
    }

    func scan() {
        guard !isBusy else { return }
        scanRequested = true
        if central.state == .poweredOn {
            startScan()
        } else if central.state != .unknown && central.state != .resetting {
            scanRequested = false
            showError("Bluetooth is unavailable. Turn it on and allow KeyRelay to use it in System Settings.")
        } else {
            status = "Waiting for Bluetooth…"
        }
    }

    func claim(code: String) {
        do {
            let parsed = try KeyRelayProtocol.pairingCode(code)
            var bytes = [UInt8](repeating: 0, count: 32)
            guard SecRandomCopyBytes(kSecRandomDefault, bytes.count, &bytes) == errSecSuccess else {
                throw ClientError.message("Could not create a secure owner token.")
            }
            start(.claim(parsed, Data(bytes)), message: "Claiming stick…")
        } catch {
            showError(error.localizedDescription)
        }
    }

    func send(_ string: String, remember: Bool, fromClipboard: Bool = false) {
        do {
            let payload = try KeyRelayProtocol.ascii(string)
            start(.send(payload, remember), message: fromClipboard ? "Sending clipboard text…" : "Sending text…")
        } catch {
            showError(error.localizedDescription)
        }
    }

    func repeatLast() {
        start(.repeatLast, message: "Asking stick to repeat its last text…")
    }

    func stop() {
        if isBusy {
            if case .claim = action { return }
            stopRequested = true
            status = "Stopping…"
        } else {
            start(.stop, message: "Stopping…")
        }
    }

    private func start(_ newAction: Action, message: String) {
        guard !isBusy else { return }
        guard central.state == .poweredOn else {
            showError("Bluetooth is unavailable. Turn it on and allow KeyRelay to use it in System Settings.")
            return
        }
        guard let selectedID, let peripheral = peripherals[selectedID] else {
            showError("Select a stick first.")
            return
        }
        if case .claim = newAction {
            ownerToken = nil
        } else {
            guard let token = TokenStore.load(for: selectedID) else {
                showError("This Mac has not claimed that stick yet. Press Claim selected first.")
                return
            }
            ownerToken = token
        }

        central.stopScan()
        scanRequested = false
        scanGeneration += 1
        action = newAction
        activePeripheral = peripheral
        control = nil
        text = nil
        frames = []
        stopRequested = false
        isBusy = true
        status = message
        central.connect(peripheral)
        armTimeout()
    }

    private func startScan() {
        scanRequested = false
        scanGeneration += 1
        let generation = scanGeneration
        sticks = []
        peripherals = [:]
        selectedID = nil
        status = "Scanning for five seconds…"
        central.scanForPeripherals(withServices: [CBUUID(string: KeyRelayProtocol.service)])
        DispatchQueue.main.asyncAfter(deadline: .now() + 5) { [weak self] in
            guard let self, self.scanGeneration == generation else { return }
            self.central.stopScan()
            self.status = self.sticks.isEmpty ? "No KeyRelay sticks found." : "Select a stick, then claim it or send text."
        }
    }

    private func prepareFrames() {
        guard let action, let control else { return }
        if case let .claim(code, token) = action {
            frames = [Frame(characteristic: control, data: KeyRelayProtocol.claimFrame(code: code, token: token))]
        } else {
            guard let ownerToken else {
                fail("This Mac has not claimed that stick yet.")
                return
            }
            frames = [Frame(characteristic: control, data: Data([KeyRelayProtocol.auth]) + ownerToken)]
            if stopRequested {
                frames.append(Frame(characteristic: control, data: Data([KeyRelayProtocol.cancel])))
            } else {
                switch action {
                case let .send(payload, remember):
                    guard let text else { fail("The stick's text channel is unavailable."); return }
                    frames.append(Frame(characteristic: control, data: Data([KeyRelayProtocol.setPersistence, remember ? 1 : 0])))
                    frames.append(Frame(characteristic: control, data: KeyRelayProtocol.beginFrame(payload)))
                    frames += KeyRelayProtocol.textFrames(payload).map { Frame(characteristic: text, data: $0) }
                    frames.append(Frame(characteristic: control, data: Data([KeyRelayProtocol.type])))
                case .repeatLast:
                    frames.append(Frame(characteristic: control, data: Data([KeyRelayProtocol.repeatLast])))
                case .stop:
                    frames.append(Frame(characteristic: control, data: Data([KeyRelayProtocol.cancel])))
                case .claim:
                    break
                }
            }
        }
        writeNext()
    }

    private func writeNext() {
        guard let peripheral = activePeripheral, !frames.isEmpty else { return }
        let frame = frames.removeFirst()
        peripheral.writeValue(frame.data, for: frame.characteristic, type: .withResponse)
        armTimeout()
    }

    private func finish() {
        guard let action else { return }
        if case let .claim(_, token) = action, let deviceID = activePeripheral?.identifier {
            do {
                try TokenStore.save(token, for: deviceID)
                status = "This Mac now owns the selected stick."
            } catch {
                showError(error.localizedDescription)
            }
        } else if stopRequested {
            status = "Stopped."
        } else {
            switch action {
            case .send: status = "Typing started on stick."
            case .repeatLast: status = "Repeat requested."
            case .stop: status = "Stop requested."
            case .claim: break
            }
        }
        close()
    }

    private func fail(_ message: String) {
        showError(message)
        close()
    }

    private func close() {
        timeout?.cancel()
        timeout = nil
        action = nil
        ownerToken = nil
        frames = []
        control = nil
        text = nil
        stopRequested = false
        isBusy = false
        if let peripheral = activePeripheral {
            central.cancelPeripheralConnection(peripheral)
        }
        activePeripheral = nil
    }

    private func armTimeout() {
        timeout?.cancel()
        let task = DispatchWorkItem { [weak self] in
            guard self?.isBusy == true else { return }
            self?.fail("The stick did not respond. Check that it is nearby and try again.")
        }
        timeout = task
        DispatchQueue.main.asyncAfter(deadline: .now() + 20, execute: task)
    }

    private func showError(_ message: String) {
        status = "Action failed."
        alert = ClientAlert(message: message)
    }
}

extension KeyRelayClient: CBCentralManagerDelegate, CBPeripheralDelegate {
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        if central.state == .poweredOn, scanRequested {
            startScan()
        } else if central.state != .poweredOn, isBusy {
            fail("Bluetooth became unavailable.")
        } else if central.state != .poweredOn, scanRequested,
                  central.state != .unknown, central.state != .resetting {
            scanRequested = false
            showError("Bluetooth is unavailable. Turn it on and allow KeyRelay to use it in System Settings.")
        }
    }

    func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral,
                        advertisementData: [String: Any], rssi RSSI: NSNumber) {
        guard peripherals[peripheral.identifier] == nil else { return }
        peripherals[peripheral.identifier] = peripheral
        let name = peripheral.name ?? advertisementData[CBAdvertisementDataLocalNameKey] as? String ?? "Unnamed device"
        sticks.append(Stick(id: peripheral.identifier, name: name))
        sticks.sort { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }

    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        guard peripheral == activePeripheral else { return }
        peripheral.delegate = self
        peripheral.discoverServices([CBUUID(string: KeyRelayProtocol.service)])
        armTimeout()
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        guard peripheral == activePeripheral else { return }
        fail(error?.localizedDescription ?? "Could not connect to the stick.")
    }

    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
        guard peripheral == activePeripheral, isBusy else { return }
        fail(error?.localizedDescription ?? "The stick disconnected before the action finished.")
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard peripheral == activePeripheral else { return }
        if let error { fail(error.localizedDescription); return }
        guard let service = peripheral.services?.first(where: { $0.uuid == CBUUID(string: KeyRelayProtocol.service) }) else {
            fail("The selected device does not provide the KeyRelay service.")
            return
        }
        peripheral.discoverCharacteristics([
            CBUUID(string: KeyRelayProtocol.control),
            CBUUID(string: KeyRelayProtocol.text),
            CBUUID(string: KeyRelayProtocol.status)
        ], for: service)
        armTimeout()
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard peripheral == activePeripheral else { return }
        if let error { fail(error.localizedDescription); return }
        control = service.characteristics?.first(where: { $0.uuid == CBUUID(string: KeyRelayProtocol.control) })
        text = service.characteristics?.first(where: { $0.uuid == CBUUID(string: KeyRelayProtocol.text) })
        guard let status = service.characteristics?.first(where: { $0.uuid == CBUUID(string: KeyRelayProtocol.status) }),
              control != nil, text != nil else {
            fail("The stick is missing a required Bluetooth channel.")
            return
        }
        peripheral.setNotifyValue(true, for: status)
        armTimeout()
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == activePeripheral else { return }
        if let error { fail(error.localizedDescription); return }
        guard characteristic.isNotifying else { fail("Could not subscribe to stick status."); return }
        prepareFrames()
    }

    func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == activePeripheral, isBusy else { return }
        if let error { fail(error.localizedDescription); return }
        if stopRequested, let control, !frames.isEmpty {
            frames = [Frame(characteristic: control, data: Data([KeyRelayProtocol.cancel]))]
        }
        if frames.isEmpty { finish() } else { writeNext() }
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == activePeripheral else { return }
        if let error { fail(error.localizedDescription); return }
        guard let data = characteristic.value else { return }
        let message = KeyRelayProtocol.statusMessage(data)
        if data.first == 5, isBusy {
            fail(message)
        } else if isBusy {
            status = message
        }
    }
}
