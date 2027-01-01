import Foundation

/// Delete Rejected: the folder's rejects to the Trash, once confirmed (README
/// *A folder of pictures*).
///
/// Nothing is ever deleted outright: a file and the settings saved beside it
/// go to the Trash, from where Finder's Put Back returns them. A duplicate is
/// not a file, so a rejected one goes alone; and a file goes only if no
/// duplicate of it is still wanted, as they would all go with it.
struct RejectedPlan: Equatable {
    /// The files to move to the Trash, with whatever duplicates they have.
    var files: [URL] = []
    /// The rejected duplicates of files that stay.
    var duplicates: [URL] = []
    /// The rejected files that stay: a duplicate of theirs is not rejected.
    var kept: [URL] = []

    init(items: [URL], flags: [URL: ImageLibrary.Flag]) {
        var wanted: Set<URL> = []
        for item in items where item.isDuplicate && flags[item] != .reject { wanted.insert(item.itemFile) }
        for item in items where !item.isDuplicate && flags[item] == .reject {
            if wanted.contains(item) { kept.append(item) } else { files.append(item) }
        }
        let going = Set(files)
        duplicates = items.filter { $0.isDuplicate && flags[$0] == .reject && !going.contains($0.itemFile) }
    }

    /// Nothing to delete: no rejects, or only ones that stay.
    var isEmpty: Bool { files.isEmpty && duplicates.isEmpty }

    /// What the confirmation asks and says, `noun` being picture or clip.
    func question(_ noun: String) -> (title: String, text: String) {
        var title: String, text: [String] = []
        if files.count == 1 {
            title = "Move the rejected \(noun) \(files[0].itemName) to the Trash?"
        } else if !files.isEmpty {
            title = "Move \(files.count) rejected \(noun)s to the Trash?"
        } else if duplicates.count == 1 {
            title = "Delete the rejected duplicate \(duplicates[0].itemName)?"
        } else if !duplicates.isEmpty {
            title = "Delete \(duplicates.count) rejected duplicates?"
        } else {
            title = kept.isEmpty ? "No \(noun) here is rejected" : "Nothing to delete"
        }
        if !files.isEmpty {
            text.append(files.count == 1
                ? "The file goes to the Trash, with any settings saved beside it, and can be put back from there."
                : "The files go to the Trash, with any settings saved beside them, and can be put back from there.")
        }
        if !duplicates.isEmpty {
            if files.isEmpty {
                text.append(duplicates.count == 1 ? "Its settings go. The file stays." : "Their settings go. The files stay.")
            } else {
                text.append(duplicates.count == 1
                    ? "The rejected duplicate \(duplicates[0].itemName) is deleted too; its file stays."
                    : "\(duplicates.count) rejected duplicates are deleted too; their files stay.")
            }
        }
        if kept.count == 1 {
            text.append("\(kept[0].itemName) stays: a duplicate of it is not rejected.")
        } else if !kept.isEmpty {
            text.append("\(kept.count) rejected \(noun)s stay: each has a duplicate that is not rejected.")
        }
        return (title, text.joined(separator: " "))
    }
}
