import AppKit
import SwiftUI

@main
struct RedAlert3LauncherApp: App {
    @StateObject private var model = Model()
    var body: some Scene {
        Window("Red Alert 3 Launcher", id: "main") {
            MainView().environmentObject(model).frame(minWidth: 620, minHeight: 640)
        }
        .windowResizability(.contentMinSize)
        Settings { SettingsView().environmentObject(model) }
    }
}

struct MainView: View {
    @EnvironmentObject var model: Model
    @State private var showLog = false

    var body: some View {
        VStack(spacing: 0) {
            Form {
                gameSection
                filesSection
                installSection.disabled(model.isBusy)
                if model.target == .ios || (model.target == .mac && model.syncSaves) { signingSection }
                toolsSection
            }
            .formStyle(.grouped)
            Divider()
            actionBar
        }
        .onAppear { model.start() }
        .onChange(of: model.target) { model.requirements = []; model.devices = []; model.check() }
        .onChange(of: model.title) { model.files = []; model.result = nil; model.scan(); model.check() }
        .onChange(of: model.team) { model.teamChanged() }
    }

    private var gameSection: some View {
        Section("Game") {
            Picker("Game", selection: $model.title) { ForEach(Title.allCases) { Text($0.label).tag($0) } }
                .pickerStyle(.segmented).disabled(model.isBusy)
        }
    }

    private var filesSection: some View {
        Section("Your game files") {
            LabeledContent {
                Button("Choose…", action: chooseFolder).disabled(model.isBusy)
            } label: {
                ForEach(model.title.games, id: \.self) { game in
                    Text(model.folder(game).isEmpty ? "No \(game.name) folder chosen" : model.folder(game)).lineLimit(1).truncationMode(.middle)
                }
                Text("Pick the folder of your own copy from Steam, or the whole Steam library. This app contains no game files.")
            }
            if model.isScanning && model.files.isEmpty { ProgressView().controlSize(.small) }
            ForEach(model.files) { StatusRow(item: $0) }
        }
    }

    private var installSection: some View {
        Section("Install") {
            Picker("Device type", selection: $model.target) { ForEach(Target.allCases) { Text($0.label).tag($0) } }
                .pickerStyle(.segmented)
            if model.target == .mac {
                LabeledContent("Installs to", value: "Applications, with your game files inside")
                Toggle("Play in a window", isOn: $model.windowed)
            } else {
                HStack {
                    Picker("Device", selection: $model.device) {
                        if model.devices.isEmpty { Text(model.isChecking ? "Looking…" : "None found").tag("") }
                        ForEach(model.devices) { Text($0.name).tag($0.id) }
                    }
                    Button("Refresh") { model.check() }.disabled(model.isChecking)
                }
                Toggle("Copy my game files to the device", isOn: $model.copyFiles)
            }
            if model.target == .ios {
                Toggle(isOn: $model.renewal) {
                    Text("Keep it from expiring with Renewal")
                    if Model.hasRenewal { Text("Renewal gets a copy of the app and installs it again before it expires. If its library is on a server, it keeps your game files there too and can put them back.") } else { Text("Needs [Renewal](https://github.com/Sausagerolls/renewal), a free tool for this Mac. Install it, then open this window again.") }
                }
                .disabled(!Model.hasRenewal)
            }
            if model.target != .android {
                Toggle(isOn: $model.syncSaves) {
                    Text("Sync saved games with iCloud")
                    Text("Between your iPhone, iPad and Mac, for profiles with the same name. Needs a paid Apple developer account.")
                }
            }
            Toggle(isOn: $model.films) {
                Text("Include the films")
                Text("The campaign's film scenes take 2 to 4 GB; the rest takes about 4 GB. Each game has its own.")
            }
        }
    }

    private var signingSection: some View {
        Section {
            if model.teams.isEmpty {
                TextField("Team ID", text: $model.team, prompt: Text("ABCDE12345"))
            } else {
                Picker("Team", selection: $model.team) {
                    if !model.teams.contains(where: { $0.id == model.team }) { Text("Choose…").tag(model.team) }
                    ForEach(model.teams) { Text("\($0.name) (\($0.id))").tag($0.id) }
                }
            }
            TextField("App ID", text: $model.appID, prompt: Text("com.yourname.redalert3")).onSubmit { model.check() }
        } header: {
            Text(model.target == .mac ? "iCloud: use the same app ID as on your iPhone or iPad" : "Apple signing")
        } footer: {
            Text((model.title == .redAlert3 ? "" : "Uprising is an app of its own, with .uprising added to the app ID. ") + (model.target == .mac ? "Install on your iPhone or iPad first: that creates the iCloud folder." : model.syncSaves
                ? "If no signing profile on this Mac fits, the build registers this app ID, your device and the iCloud container iCloud.\(model.appID) with your Apple account. Apple does not let you delete a container later."
                : "If no signing profile on this Mac fits, the build registers this app ID and your device with your Apple account."))
                .font(.caption).foregroundStyle(.secondary)
        }
        .disabled(model.isBusy)
    }

    private var toolsSection: some View {
        Section {
            if model.requirements.isEmpty { ProgressView().controlSize(.small) }
            ForEach(model.requirements) { StatusRow(item: $0) }
        } header: {
            HStack {
                Text("Tools needed to build")
                Spacer()
                if model.installable.isEmpty {
                    Button("Check Again") { model.scan(); model.check() }.disabled(model.isBusy || model.isChecking)
                } else {
                    Button("Install Missing Tools", action: model.installMissing).disabled(model.isBusy)
                }
            }
        } footer: {
            if model.installable.contains(where: { $0.id == "android-sdk" }) {
                Text("Installing the Android SDK accepts Google's Android SDK licence.").font(.caption).foregroundStyle(.secondary)
            }
        }
    }

    private var actionBar: some View {
        VStack(alignment: .leading, spacing: 10) {
            if let result = model.result {
                Label(result.text, systemImage: result.ok ? "checkmark.circle.fill" : "exclamationmark.triangle.fill")
                    .foregroundStyle(result.ok ? .green : .red).textSelection(.enabled)
            }
            HStack {
                if let activity = model.activity {
                    ProgressView().controlSize(.small)
                    Text(activity)
                } else if let blocker = model.blocker {
                    Text(blocker).foregroundStyle(.secondary)
                }
                Spacer()
                if !model.log.isEmpty { Button(showLog ? "Hide Log" : "Show Log") { showLog.toggle() } }
                if model.isBusy {
                    Button("Stop", role: .cancel, action: model.cancel)
                } else {
                    if model.target == .mac {
                        ForEach(model.title.games.filter { model.installedApp($0) != nil }, id: \.self) { game in Button(model.title == .both ? "Play \(Title(rawValue: game.rawValue)!.label)" : "Play") { model.play(game) } }
                    } else {
                        Menu("More") {
                            if model.target == .ios { Button("Build and Save IPA…", action: model.saveIPA).disabled(model.buildBlocker != nil) }
                            Group {
                                Button("Copy Files Only", action: model.copyOnly)
                                Button("Get the Device's Log", action: model.showDeviceLog)
                            }
                            .disabled(model.blocker != nil)
                        }
                        .fixedSize()
                    }
                    Button("Build and Install", action: model.buildAndInstall)
                        .keyboardShortcut(.defaultAction).disabled(model.blocker != nil)
                }
            }
            if showLog && !model.log.isEmpty { LogView(text: model.log).frame(height: 180) }
        }
        .padding()
    }

    private func chooseFolder() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.prompt = "Choose"
        if panel.runModal() == .OK, let url = panel.url { model.choose(url) }
    }
}

struct StatusRow: View {
    let item: Requirement
    var body: some View {
        LabeledContent {
            if let link = item.link { Link("Get it", destination: link) } else { Text(item.detail).lineLimit(1).truncationMode(.middle) }
        } label: {
            Label { Text(item.name) } icon: {
                Image(systemName: item.isInstalled ? "checkmark.circle.fill" : "xmark.circle.fill").foregroundStyle(item.isInstalled ? .green : .red)
            }
        }
        .accessibilityElement(children: .combine)
        .accessibilityValue(item.isInstalled ? "Ready" : "Missing")
    }
}

struct LogView: View {
    let text: String
    var body: some View {
        ScrollViewReader { proxy in
            ScrollView {
                Text(text.suffix(20_000)).font(.system(size: 11, design: .monospaced)).textSelection(.enabled)
                    .frame(maxWidth: .infinity, alignment: .leading).padding(6)
                Color.clear.frame(height: 1).id("end")
            }
            .background(.background.secondary)
            .onChange(of: text) { proxy.scrollTo("end") }
        }
    }
}

struct SettingsView: View {
    @EnvironmentObject var model: Model
    var body: some View {
        Form {
            Section {
                TextField("Work folder", text: $model.workFolder)
                TextField("Android SDK", text: $model.androidSDK, prompt: Text("Found or installed automatically"))
            } footer: {
                Text("Builds and downloaded tools go in the work folder. It will hold code made from your copy of the game, so do not share it. An external drive is fine if it is formatted as APFS.")
                    .font(.caption).foregroundStyle(.secondary)
            }
        }
        .formStyle(.grouped).frame(width: 520).onDisappear { model.scan(); model.check() }
    }
}
