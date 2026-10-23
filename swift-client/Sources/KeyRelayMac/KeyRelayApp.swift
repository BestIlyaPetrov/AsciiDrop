import AppKit
import SwiftUI

@main
struct KeyRelayApp: App {
    var body: some Scene {
        WindowGroup("KeyRelay") {
            ContentView()
        }
        .windowResizability(.contentMinSize)
    }
}

private struct ContentView: View {
    @StateObject private var client = KeyRelayClient()
    @State private var pairingCode = ""
    @State private var text = ""
    @State private var remember = false

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack {
                Text("Nearby sticks").font(.headline)
                Spacer()
                Button("Scan") { client.scan() }.disabled(client.isBusy)
                Button("Claim selected") { client.claim(code: pairingCode) }.disabled(client.isBusy)
            }

            List(client.sticks, selection: $client.selectedID) { stick in
                Text("\(stick.name) — \(stick.id.uuidString)")
                    .tag(stick.id)
            }
            .frame(minHeight: 95)

            HStack {
                Text("Four-digit code shown on stick")
                TextField("Code", text: $pairingCode)
                    .frame(width: 75)
                    .textFieldStyle(.roundedBorder)
            }

            Text("Text to type (ASCII in V1)")
            TextEditor(text: $text)
                .font(.body.monospaced())
                .frame(minHeight: 145)
                .overlay(RoundedRectangle(cornerRadius: 5).stroke(.quaternary))

            HStack {
                Button("Type") { client.send(text, remember: remember) }.disabled(client.isBusy)
                Button("Paste") {
                    guard let clipboard = NSPasteboard.general.string(forType: .string) else {
                        client.alert = ClientAlert(message: "The clipboard does not contain plain text.")
                        return
                    }
                    client.send(clipboard, remember: remember, fromClipboard: true)
                }
                .disabled(client.isBusy)
                Button("Repeat last") { client.repeatLast() }.disabled(client.isBusy)
                Button("Stop") { client.stop() }
            }

            Toggle("Remember last text after unplugging", isOn: $remember)

            Divider()
            Text(client.status)
                .font(.callout)
                .foregroundStyle(.secondary)
                .frame(maxWidth: .infinity, alignment: .leading)
        }
        .padding(18)
        .frame(minWidth: 560, minHeight: 440)
        .alert(item: $client.alert) { alert in
            Alert(title: Text("KeyRelay"), message: Text(alert.message), dismissButton: .default(Text("OK")))
        }
    }
}
