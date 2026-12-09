import Foundation

/// Duplicates: a second edit of the same RAW file or clip, or a third, each
/// with settings, a flag and an undo history of its own, and no second file
/// on disk (README *A folder of pictures*).
///
/// An item of a folder is a URL: the file's own for the file itself, and for
/// a duplicate the file's URL with its number as the fragment,
/// `…/DSC_0871.NEF#2`, so that everything keyed by item (the selection, the
/// flags, the histories, the thumbnails) tells them apart, while the file is
/// still the one read. Whatever is named or written for an item goes through
/// these: the library's record, the sidecar, an export's name.
extension URL {
    /// 0 for the file itself; 2, 3, … for its duplicates.
    var duplicateNumber: Int {
        guard isFileURL, let fragment, let number = Int(fragment), number >= 2 else { return 0 }
        return number
    }

    var isDuplicate: Bool { duplicateNumber > 0 }

    /// The file an item is of: itself, or the file a duplicate is of.
    var itemFile: URL { isDuplicate ? URL(fileURLWithPath: path) : self }

    /// Duplicate `number` of the file this item is of.
    func duplicate(_ number: Int) -> URL {
        guard var parts = URLComponents(url: itemFile, resolvingAgainstBaseURL: false) else { return self }
        parts.fragment = String(number)
        return parts.url ?? self
    }

    /// As the sidebar, the status line and the batches name it:
    /// "DSC_0871.NEF", "DSC_0871.NEF 2".
    var itemName: String { isDuplicate ? "\(lastPathComponent) \(duplicateNumber)" : lastPathComponent }

    /// Its record's name in the library's folder file: "DSC_0871.NEF",
    /// "DSC_0871.NEF#2". No RAW file or movie has a name ending so.
    var recordName: String { isDuplicate ? "\(lastPathComponent)#\(duplicateNumber)" : lastPathComponent }

    /// The start of an export's name, before its film's: "DSC_0871",
    /// "DSC_0871-2", so a duplicate's print never takes its file's place.
    var exportStem: String {
        let stem = itemFile.deletingPathExtension().lastPathComponent
        return isDuplicate ? "\(stem)-\(duplicateNumber)" : stem
    }

    /// The folder an item is in.
    var itemFolder: URL { itemFile.deletingLastPathComponent() }
}

enum Duplicates {
    /// The item a record's name in `folder` stands for: "DSC_0871.NEF#2" is
    /// duplicate 2 of DSC_0871.NEF; any other name, the file of that name.
    static func item(named name: String, in folder: URL) -> URL {
        if let hash = name.lastIndex(of: "#"), let number = Int(name[name.index(after: hash)...]), number >= 2 {
            return folder.appendingPathComponent(String(name[..<hash])).duplicate(number)
        }
        return folder.appendingPathComponent(name)
    }

    /// The file name and duplicate number a sidecar's name stands for:
    /// "DSC_0871.NEF.2.flx" for duplicate 2 of DSC_0871.NEF.
    static func sidecarDuplicate(_ name: String, sidecarExtension: String) -> (file: String, number: Int)? {
        guard name.hasSuffix("." + sidecarExtension) else { return nil }
        let stem = name.dropLast(sidecarExtension.count + 1)
        guard let dot = stem.lastIndex(of: "."), let number = Int(stem[stem.index(after: dot)...]), number >= 2
        else { return nil }
        return (String(stem[..<dot]), number)
    }
}
