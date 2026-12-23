import Foundation

/// Where Export and Export Selected first offer to save, in Stills and
/// Motion, chosen in Settings and kept between launches: the folder of the
/// picture or clip, or a folder of the person's own. Either way the panel
/// lets them choose another for one export. A folder of their own that is not
/// there, on a drive taken away, gives way to the picture's or clip's until it
/// is back.
enum ExportDestination: String, CaseIterable, Identifiable {
    /// The folder the picture or clip is in, and for Export Selected the
    /// folder on show.
    case pictureFolder = "picture"
    /// The folder kept under `folderKey`.
    case ownFolder = "folder"

    var id: String { rawValue }
    static let key = "exportDestination"
    static let folderKey = "exportDestinationFolder"

    static func current(_ defaults: UserDefaults) -> ExportDestination {
        ExportDestination(rawValue: defaults.string(forKey: key) ?? "") ?? .pictureFolder
    }

    /// The folder of one's own as set, there or not; nil where none is.
    static func ownFolder(_ defaults: UserDefaults) -> URL? {
        guard let path = defaults.string(forKey: folderKey), !path.isEmpty else { return nil }
        return URL(fileURLWithPath: path, isDirectory: true)
    }

    static func isFolder(_ url: URL) -> Bool {
        var folder: ObjCBool = false
        return FileManager.default.fileExists(atPath: url.path, isDirectory: &folder) && folder.boolValue
    }

    /// The folder a panel opens at for a picture or clip in `itemFolder`: the
    /// folder of one's own when it is chosen and there, else `itemFolder`.
    /// Read as the panel is asked for, never while drawing: a folder on a
    /// network drive can be slow to answer.
    static func start(for itemFolder: URL?, _ defaults: UserDefaults) -> URL? {
        if current(defaults) == .ownFolder, let own = ownFolder(defaults), isFolder(own) { return own }
        return itemFolder
    }
}
