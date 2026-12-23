// swift-tools-version:5.9
import PackageDescription

let package = Package(
    name: "RedAlert3Launcher",
    platforms: [.macOS(.v14)],
    targets: [
        .executableTarget(name: "RedAlert3Launcher"),
        .testTarget(name: "RedAlert3LauncherTests", dependencies: ["RedAlert3Launcher"]),
    ]
)
