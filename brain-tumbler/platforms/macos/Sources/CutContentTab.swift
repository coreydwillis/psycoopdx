import AppKit
import SwiftUI
import UniformTypeIdentifiers

struct CutLevel: Identifiable, Equatable {
    let id: String
    let title: String
    let about: String
}

/// Leftover levels from the player's own disc image, through the cut-levels program (native/levels).
/// The Linux launcher's core/cut_content.py does the same.
enum CutContent {
    struct Failure: LocalizedError {
        let errorDescription: String?
    }

    /// The levels that are ready to play
    static func levels(gameDir: String) throws -> [CutLevel] {
        try run(["list", gameDir]).filter { $0[0] == "level" && $0.count > 3 }
            .map { CutLevel(id: $0[1], title: $0[2], about: $0[3]) }
    }

    /// Converts every level on the disc image and puts them in the game folder
    static func add(image: String, gameDir: String, progress: @escaping (String) -> Void) throws {
        _ = try run(["add", image, gameDir]) { words in
            if words[0] == "converting", words.count > 3 {
                progress("Converting \(words[1]) of \(words[2]): \(words[3])")
            }
        }
    }

    static func remove(gameDir: String) throws {
        _ = try run(["remove", gameDir])
    }

    private static func run(_ arguments: [String], onLine: ([String]) -> Void = { _ in }) throws -> [[String]] {
        let tool = Bundle.main.bundleURL.appendingPathComponent("Contents/Helpers/cut-levels")
        guard FileManager.default.isExecutableFile(atPath: tool.path) else {
            throw Failure(errorDescription: "The converter is missing. Install Brain Tumbler again to put it back.")
        }
        let program = Process()
        let output = Pipe()
        program.executableURL = tool
        program.arguments = arguments
        program.standardInput = FileHandle.nullDevice
        program.standardOutput = output
        try program.run()
        var lines: [[String]] = []
        var rest = Data()
        while case let data = output.fileHandleForReading.availableData, !data.isEmpty {
            rest.append(data)
            while let end = rest.firstIndex(of: 10) {
                let words = String(decoding: rest[rest.startIndex..<end], as: UTF8.self).components(separatedBy: "\t")
                rest = Data(rest[rest.index(after: end)...])
                lines.append(words)
                onLine(words)
            }
        }
        program.waitUntilExit()
        if program.terminationStatus != 0 {
            let error = lines.first { $0[0] == "error" && $0.count > 1 }
            throw Failure(errorDescription: error?[1] ?? "The converter stopped early.")
        }
        return lines
    }
}

/// The Cut Content tab: convert leftover levels from the player's own disc image, and play them
struct CutContentSections: View {
    let gameDir: String
    @Binding var changingFiles: Bool
    let gameRunning: () -> Bool
    let play: (String) -> Void
    let notify: (String) -> Void
    @State private var levels: [CutLevel] = []
    @State private var picked = ""
    @State private var status = ""
    @State private var busy = false

    var body: some View {
        Section {
            row("PS2 Disc Image", status.isEmpty ? "An .iso file of your own US copy. It's only read, never changed." : status) {
                Button("Choose…", action: chooseDisc)
            }
            if !levels.isEmpty {
                Picker(selection: $picked) {
                    ForEach(levels) { Text($0.title).tag($0.id) }
                } label: {
                    Text("Level")
                    Text(levels.first { $0.id == picked }?.about ?? "")
                }
                row("Play Level", "Starts single player in this level, with your gameplay options.") {
                    Button("Play Level") { play(picked) }
                        .buttonStyle(.borderedProminent)
                        .accessibilityIdentifier("Play Level")
                }
                row("Remove Levels", "Takes the converted levels out of the game.") {
                    Button("Remove") {
                        work(done: "The levels are out of the game.") { try CutContent.remove(gameDir: $0) }
                    }
                }
            }
        } header: {
            Text("Levels From the PS2 Disc")
        } footer: {
            Text("The PS2 disc still has 11 test levels and early maps that the PC game doesn't. They're unfinished. "
                + "Nothing is saved while you play one, so your story stays as it is.")
        }
        .disabled(busy || changingFiles)
        .onAppear { work { _ in } }
        .onChange(of: changingFiles) { _, active in if !active && !busy { work { _ in } } }
    }

    private func row<Buttons: View>(_ title: String, _ detail: String, @ViewBuilder button: () -> Buttons) -> some View {
        LabeledContent {
            button()
        } label: {
            Text(title)
            Text(detail)
        }
    }

    private func chooseDisc() {
        let panel = NSOpenPanel()
        panel.title = "Choose Your PS2 Disc Image"
        panel.allowedContentTypes = [UTType(filenameExtension: "iso") ?? .diskImage]
        guard panel.runModal() == .OK, let image = panel.url else { return }
        status = "Reading the disc image…"
        work(done: "The levels are ready to play.") { game in
            try CutContent.add(image: image.path, gameDir: game) { text in
                DispatchQueue.main.async { status = text }
            }
        }
    }

    /// Runs a task beside the window, then shows the levels that are there. Without a `done` text it's silent.
    private func work(done: String? = nil, _ task: @escaping (String) throws -> Void) {
        guard !busy, !changingFiles else { return }
        if done != nil && gameRunning() {
            status = ""
            notify("Close Psychonauts first.")
            return
        }
        changingFiles = done != nil
        let game = gameDir
        busy = true
        DispatchQueue.global(qos: .userInitiated).async {
            var failure: Error?
            var found: [CutLevel] = []
            do { try task(game) } catch { failure = error }
            do { found = try CutContent.levels(gameDir: game) } catch { failure = failure ?? error }
            let ready = found
            let problem = failure?.localizedDescription
            DispatchQueue.main.async {
                if done != nil { changingFiles = false }
                busy = false
                status = ""
                levels = ready
                if !ready.contains(where: { $0.id == picked }) { picked = ready.first?.id ?? "" }
                guard let done else { return }
                guard let problem else { return notify(done) }
                let alert = NSAlert()
                alert.messageText = "Cut Content"
                alert.informativeText = problem
                alert.runModal()
            }
        }
    }
}
