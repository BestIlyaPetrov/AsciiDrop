import AppKit
import SwiftUI

@main
struct AsciiDropApp: App {
    @StateObject private var client = AsciiDropClient()

    var body: some Scene {
        Window("AsciiDrop", id: "main") {
            ContentView(client: client)
        }
        .windowResizability(.contentMinSize)
    }
}

private struct ContentView: View {
    @ObservedObject var client: AsciiDropClient
    @State private var pairingCode = ""
    @State private var confirmForget = false
    @State private var text = ""
    @State private var remember = false

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack {
                Image(nsImage: NSApp.applicationIconImage)
                    .resizable()
                    .frame(width: 36, height: 36)
                    .accessibilityHidden(true)
                Circle()
                    .fill(client.state == .connected ? Color.green : Color.orange)
                    .frame(width: 9, height: 9)
                Text(client.pairing ? "Nearby sticks" : client.preferred?.name ?? "AsciiDrop")
                    .font(.headline)
                Text(client.state.rawValue).foregroundStyle(.secondary)
                Spacer()
                if client.pairing {
                    if client.preferred != nil {
                        Button("Back") { client.usePreferred() }
                            .disabled(client.joining)
                    }
                    Button("Scan again") { client.reconnect() }.disabled(client.joining)
                } else {
                    Menu("Settings") {
                        if let preferred = client.preferred {
                            Text(preferred.id.uuidString)
                        }
                        Button("Reconnect") { client.reconnect() }
                        Button("Pair or switch stick…") { client.showPairing() }
                        Button("Forget stick…", role: .destructive) { confirmForget = true }
                    }
                    .fixedSize()
                    .disabled(client.sending || client.state == .authenticating)
                }
            }
            Divider()
            if client.pairing {
                pairingView
            } else {
                editor.disabled(client.state != .connected)
            }
            Divider()
            Text(client.status)
                .font(.callout)
                .foregroundStyle(.secondary)
                .frame(maxWidth: .infinity, alignment: .leading)
        }
        .padding(18)
        .frame(minWidth: 560, minHeight: 390)
        .onChange(of: client.selectedID) { _ in pairingCode = "" }
        .confirmationDialog("Forget this stick?", isPresented: $confirmForget) {
            Button("Forget stick", role: .destructive) { client.forget() }
        } message: {
            Text("This deletes the key shared with the Python sender on this Mac. You’ll need the stick’s four-digit code to pair again.")
        }
        .alert(item: $client.alert) { alert in
            Alert(title: Text("AsciiDrop"), message: Text(alert.message), dismissButton: .default(Text("OK")))
        }
    }

    private var pairingView: some View {
        VStack(alignment: .leading, spacing: 12) {
            List(client.sticks, selection: $client.selectedID) { stick in
                Text("\(stick.name) — \(stick.id.uuidString)").tag(stick.id)
            }
            .frame(minHeight: 95)
            Button("Use saved key") { client.join() }
                .disabled(client.selectedID == nil)
            Text("For a new pairing, hold BOOT for three seconds and enter the code on the stick.")
                .font(.callout)
            HStack {
                TextField("Code", text: $pairingCode)
                    .frame(width: 75)
                    .textFieldStyle(.roundedBorder)
                Button("Pair") {
                    client.join(code: pairingCode)
                    pairingCode = ""
                }
                .disabled(client.selectedID == nil || pairingCode.count != 4)
            }
        }
        .disabled(client.joining || client.state == .offline)
    }

    private func paste(secure: Bool) {
        guard let clipboard = NSPasteboard.general.string(forType: .string) else {
            client.alert = ClientAlert(message: "The clipboard does not contain plain text.")
            return
        }
        client.send(clipboard, remember: remember, secure: secure)
    }

    private var editor: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Text to type (ASCII)")
            TextEditor(text: $text)
                .font(.body.monospaced())
                .frame(minHeight: 145)
                .overlay(RoundedRectangle(cornerRadius: 5).stroke(.quaternary))
            HStack {
                Group {
                    Button("Type") { client.send(text, remember: remember) }
                    Button("Paste") { paste(secure: false) }
                    Button("Secure Paste") { paste(secure: true) }
                        .help("Type once without saving on the stick. Repeat keeps the previous ordinary text.")
                    Button("Repeat last") { client.repeatLast() }
                }
                .disabled(client.sending)
                Button("Stop") { client.stop() }
            }
            Toggle("Remember last text after unplugging", isOn: $remember)
        }
    }
}
