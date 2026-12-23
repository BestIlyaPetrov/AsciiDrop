import AppKit
import Combine
import CoreBluetooth
import Security

struct ClientAlert: Identifiable {
    let id = UUID()
    let message: String
}

final class AsciiDropClient: NSObject, ObservableObject {
    enum State: String {
        case offline = "Bluetooth unavailable"
        case searching = "Searching…"
        case connecting = "Connecting…"
        case authenticating = "Authenticating…"
        case connected = "Device Connected"
        case failed = "Needs attention"
    }

    @Published private(set) var preferred = Stick.preferred()
    @Published private(set) var pairing = false
    @Published private(set) var state = State.offline
    @Published private(set) var sticks: [Stick] = []
    @Published var selectedID: UUID?
    @Published var status = "Waiting for Bluetooth…"
    @Published var alert: ClientAlert?
    @Published private(set) var sending = false

    var joining: Bool { state == .connecting || state == .authenticating }

    private var central: CBCentralManager!
    private var nearby: [UUID: CBPeripheral] = [:]
    private var active: CBPeripheral?
    private var control: CBCharacteristic?
    private var text: CBCharacteristic?
    private var claiming = false
    private var pendingToken: Data?
    private var frames: [(CBCharacteristic, Data)] = []
    private var timer: DispatchWorkItem?
    private var completion = ""

    override init() {
        super.init()
        pairing = preferred == nil
        central = CBCentralManager(delegate: self, queue: .main)
        NSWorkspace.shared.notificationCenter.addObserver(self, selector: #selector(wake),
            name: NSWorkspace.didWakeNotification, object: nil)
    }

    @objc private func wake(_ notification: Notification) {
        guard active?.state != .connected, !joining, state != .failed else { return }
        reconnect()
    }

    func showPairing() {
        pairing = true
        reconnect()
    }

    func forget() {
        guard let preferred else { return }
        do {
            try TokenStore.forget(preferred.id)
            Stick.remember(nil)
            self.preferred = nil
            showPairing()
        } catch { showError(error.localizedDescription) }
    }

    func usePreferred() {
        pairing = false
        reconnect()
    }

    func reconnect() {
        let wasActive = active != nil
        reset()
        guard central.state == .poweredOn else {
            state = .offline
            status = "Turn on Bluetooth and allow AsciiDrop access in System Settings."
            return
        }
        if !wasActive, !pairing, let preferred,
           let saved = central.retrievePeripherals(withIdentifiers: [preferred.id]).first {
            connect(saved)
        } else {
            scan()
        }
    }

    private func scan() {
        state = .searching
        sticks = []
        selectedID = nil
        nearby = [:]
        status = pairing ? "Select a stick to use its saved key or pair it." : "Waiting for your stick to come within range."
        central.scanForPeripherals(withServices: [CBUUID(string: AsciiDropProtocol.service)])
    }

    func join(claim: Bool = false) {
        guard let selectedID, let peripheral = nearby[selectedID], !joining else { return }
        reset()
        claiming = claim
        connect(peripheral)
    }

    private func connect(_ peripheral: CBPeripheral) {
        central.stopScan()
        active = peripheral
        state = .connecting
        status = "Connecting to \(peripheral.name ?? "AsciiDrop")…"
        central.connect(peripheral)
        armTimeout()
    }

    private func authenticate() {
        guard let active, let control else { return }
        state = .authenticating
        do {
            let frame: Data
            if claiming {
                var bytes = [UInt8](repeating: 0, count: 32)
                guard SecRandomCopyBytes(kSecRandomDefault, bytes.count, &bytes) == errSecSuccess else {
                    throw ClientError.message("Could not create a secure owner token.")
                }
                pendingToken = Data(bytes)
                frame = AsciiDropProtocol.claimFrame(token: Data(bytes))
                status = "Pairing…"
            } else {
                let token = try TokenStore.load(for: active.identifier)
                frame = Data([AsciiDropProtocol.auth]) + token
                status = "Checking saved key…"
            }
            active.writeValue(frame, for: control, type: .withResponse)
            armTimeout()
        } catch { fail(error.localizedDescription) }
    }

    private func authenticated(_ peripheral: CBPeripheral) {
        timer?.cancel()
        let stick = Stick(id: peripheral.identifier, name: peripheral.name ?? "AsciiDrop")
        if let pendingToken {
            do { try TokenStore.save(pendingToken, for: stick.id) }
            catch {
                fail("The stick accepted pairing but its key could not be saved. \(error.localizedDescription) Pair again after fixing Keychain access.")
                return
            }
        }
        pendingToken = nil
        claiming = false
        Stick.remember(stick)
        preferred = stick
        pairing = false
        nearby = [:]
        sticks = []
        selectedID = nil
        state = .connected
        status = "Ready to type."
    }

    func send(_ string: String, remember: Bool, secure: Bool = false) {
        guard state == .connected, !sending, let control, let text else { return }
        do {
            let payload = try AsciiDropProtocol.ascii(string)
            frames = []
            if !secure {
                frames.append((control, Data([AsciiDropProtocol.setPersistence, remember ? 1 : 0])))
            }
            frames.append((control, AsciiDropProtocol.beginFrame(payload, secure: secure)))
            frames += AsciiDropProtocol.textFrames(payload).map { (text, $0) }
            frames.append((control, Data([AsciiDropProtocol.type])))
            completion = "Typing started on stick."
            status = "Sending text…"
            writeNext()
        } catch { showError(error.localizedDescription) }
    }

    func repeatLast() {
        guard state == .connected, !sending, let control else { return }
        frames = [(control, Data([AsciiDropProtocol.repeatLast]))]
        completion = "Repeat requested."
        writeNext()
    }

    func stop() {
        guard state == .connected, let control else { return }
        frames = [(control, Data([AsciiDropProtocol.cancel]))]
        completion = "Stop requested."
        if !sending { writeNext() }
    }

    private func writeNext() {
        guard let active else { return }
        sending = true
        let (channel, data) = frames.removeFirst()
        active.writeValue(data, for: channel, type: .withResponse)
        armTimeout()
    }

    private func reset() {
        timer?.cancel()
        if central.state == .poweredOn {
            central.stopScan()
            if let active { central.cancelPeripheralConnection(active) }
        }
        active?.delegate = nil
        active = nil
        control = nil
        text = nil
        pendingToken = nil
        claiming = false
        // Never replay a partially sent command after reconnecting.
        frames = []
        sending = false
    }

    private func retry(_ reason: String? = nil) {
        if claiming {
            fail("Pairing interrupted. Forget AsciiDrop in macOS Bluetooth settings, then hold BOOT and pair again.")
            return
        }
        let interrupted = sending
        reset()
        guard central.state == .poweredOn else { state = .offline; return }
        state = .searching
        status = "Connection lost. Retrying…"
        if interrupted {
            showError((reason ?? "Connection lost.") + " Check the target before sending again.")
        }
        schedule(after: 2) { $0.scan() }
    }

    private func fail(_ message: String) {
        reset()
        state = .failed
        status = message
        showError(message)
    }

    private func showError(_ message: String) {
        alert = ClientAlert(message: message)
    }

    private func schedule(after seconds: Double, _ work: @escaping (AsciiDropClient) -> Void) {
        timer?.cancel()
        let task = DispatchWorkItem { [weak self] in
            if let self { work(self) }
        }
        timer = task
        DispatchQueue.main.asyncAfter(deadline: .now() + seconds, execute: task)
    }

    private func armTimeout() {
        schedule(after: claiming && state == .connecting ? 65 : 20) { client in
            if client.state == .authenticating {
                client.fail("Authentication timed out. Retry the connection.")
            } else {
                client.retry()
            }
        }
    }
}

extension AsciiDropClient: CBCentralManagerDelegate, CBPeripheralDelegate {
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        reconnect()
    }

    func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral,
                        advertisementData: [String: Any], rssi RSSI: NSNumber) {
        guard state == .searching, active == nil else { return }
        if !pairing {
            if peripheral.identifier == preferred?.id { connect(peripheral) }
            return
        }
        guard nearby[peripheral.identifier] == nil else { return }
        nearby[peripheral.identifier] = peripheral
        let name = peripheral.name ?? advertisementData[CBAdvertisementDataLocalNameKey] as? String ?? "Unnamed device"
        sticks.append(Stick(id: peripheral.identifier, name: name))
        sticks.sort { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }

    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        guard peripheral == active else { return }
        retry()
    }

    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
        guard peripheral == active else { return }
        retry()
    }

    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        guard peripheral == active else { return }
        peripheral.delegate = self
        peripheral.discoverServices([CBUUID(string: AsciiDropProtocol.service)])
        armTimeout()
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard peripheral == active else { return }
        if let error { fail(error.localizedDescription); return }
        guard let service = peripheral.services?.first(where: { $0.uuid == CBUUID(string: AsciiDropProtocol.service) }) else {
            fail("Update the stick firmware for LE Secure Connections and pair again.")
            return
        }
        peripheral.discoverCharacteristics([
            CBUUID(string: AsciiDropProtocol.control),
            CBUUID(string: AsciiDropProtocol.text),
            CBUUID(string: AsciiDropProtocol.status)
        ], for: service)
        armTimeout()
    }

    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard peripheral == active else { return }
        if let error { fail(error.localizedDescription); return }
        control = service.characteristics?.first(where: { $0.uuid == CBUUID(string: AsciiDropProtocol.control) })
        text = service.characteristics?.first(where: { $0.uuid == CBUUID(string: AsciiDropProtocol.text) })
        guard let status = service.characteristics?.first(where: { $0.uuid == CBUUID(string: AsciiDropProtocol.status) }),
              control != nil, text != nil else {
            fail("The stick is missing a required Bluetooth channel.")
            return
        }
        self.status = claiming ? "Enter the stick’s six digits in the macOS Bluetooth dialog." : "Checking Bluetooth security…"
        peripheral.readValue(for: status)
        armTimeout()
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == active else { return }
        if let error { fail(error.localizedDescription); return }
        guard characteristic.isNotifying else { fail("Could not subscribe to stick status."); return }
        if state == .connecting { authenticate() }
    }

    func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == active else { return }
        if let error {
            if state == .authenticating {
                let hint = !claiming ? "Could not authenticate with the saved key." : "Hold BOOT and pair again."
                fail("\(hint) \(error.localizedDescription)")
            } else {
                retry(error.localizedDescription)
            }
            return
        }
        if state == .authenticating {
            authenticated(peripheral)
        } else if sending {
            if frames.isEmpty {
                timer?.cancel()
                sending = false
                status = completion
            } else {
                writeNext()
            }
        }
    }

    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == active else { return }
        if let error { fail(error.localizedDescription); return }
        guard let data = characteristic.value else { return }
        if state == .connecting && !characteristic.isNotifying {
            do {
                try AsciiDropProtocol.checkLink(data, claiming: claiming)
                peripheral.setNotifyValue(true, for: characteristic)
                armTimeout()
            } catch { fail(error.localizedDescription) }
            return
        }
        let message = AsciiDropProtocol.statusMessage(data)
        if data.first == 5, state == .authenticating {
            fail(message + (!claiming ? ". Retry or pair again." : ". Hold BOOT and pair again."))
        } else {
            status = message
        }
    }
}
