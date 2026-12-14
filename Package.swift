// swift-tools-version:6.0
import PackageDescription

// Release manifest. Each release's tag points this at that release's archive and
// checksum (on a commit that sits on no branch), so depend on a version tag, not on
// a branch.
let package = Package(
    name: "Core-VisualBoyAdvance",
    platforms: [.iOS(.v17), .tvOS(.v17), .macOS(.v14), .macCatalyst(.v17), .visionOS(.v1), .watchOS(.v9)],
    products: [.library(name: "libvisualboyadvance", targets: ["libvisualboyadvance"])],
    targets: [
        .binaryTarget(
            name: "libvisualboyadvance",
            url: "https://github.com/Provenance-Emu/Core-VisualBoyAdvance/releases/download/v0.1.0/libvisualboyadvance.xcframework.zip",
            checksum: "0000000000000000000000000000000000000000000000000000000000000000"
        )
    ]
)
