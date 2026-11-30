#include "assets/asset_sync.h"

#include "core/crash_log.h"
#include "sync/variant_codec.h"

#include <godot_cpp/classes/config_file.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_uid.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/classes/script_editor.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>

using namespace godot;

namespace yhde {

namespace {

constexpr double kScanInterval = 1.0;
// A pass over a big project takes many frames: each frame scans for at most
// this long, and the next pass waits at least a few times as long as this
// one took, so the scan never costs more than a small part of the editor's time.
constexpr int64_t kScanBudgetUsec = 1500;
constexpr double kScanPauseFactor = 4.0;
constexpr double kScanIntervalMax = 10.0;
// A file written here counts as seen once a scan finds it this long after
// the write. The editor removes files of its own right after they appear
// (orphaned .import and .uid files): those are no one's deletion.
constexpr double kSeenAfter = 2.0;
// Loop guards. The editor is asked to rescan the project at most this often.
constexpr double kEditorScanGap = 2.0;
// A file imported again and again with the same bytes (an import that
// rewrites its own .import, a broken model) is left alone after this many
// imports a minute.
constexpr int kReimportsPerMinute = 3;
// A file sent back within this long after a teammate's version arrived is an
// echo; this many echoes a minute pause sending it for a while.
constexpr double kEchoWindow = 5.0;
constexpr int kEchoesPerMinute = 3;
constexpr double kEchoPause = 120.0;
constexpr double kHotSeconds = 2.0;      // mtime has 1 s resolution: re-hash files this fresh
// A file the editor imports is shared once its .import exists, so its uid is
// the same everywhere. Imports of big models (Blender, FBX) take a while; a
// file whose import never happens (failed, disabled) is shared as is after this.
constexpr double kImportWaitMax = 180.0;
constexpr double kRetryDelay = 5.0;
constexpr size_t kCheckBatch = 2000;
// This many files vanishing in one pass is held for confirmation, and so is
// a fifth of the project's files (at least kMassDeleteMin): in a small
// project 19 of 20 files gone is as much a mistake as 2000 in a big one.
constexpr size_t kMassDelete = 20;
constexpr size_t kMassDeleteMin = 3;
// 2 adds the files that could not be written here; a version 1 file is read
// as having none (the scan finds them again).
constexpr int64_t kStateVersion = 2;
constexpr int64_t kMaxPathBytes = 1024; // AssetRules.MaxPathLength
constexpr int kMaxDependencies = 128;
constexpr double kSidecarWait = 30.0; // a received .import/.uid waits this long for its file's operation
const char *kIncomingDir = "res://.godot/yhde/incoming";
const char *kReplacedDir = "res://.godot/yhde/replaced";
const char *kImportedDir = "res://.godot/imported/";

bool is_document_path(const String &p) {
	String ext = p.get_extension().to_lower();
	return ext == "tscn" || ext == "scn" || ext == "tres" || ext == "res";
}

bool is_sidecar(const String &p) {
	return p.ends_with(".import") || p.ends_with(".uid");
}

// What Godot 4.7 imports out of the box. Extensions added by import plugins
// are learned from the .import files found in the project.
bool builtin_importable(const String &ext) {
	static const char *kExts[] = { "png", "jpg", "jpeg", "webp", "svg", "svgz", "bmp", "tga", "hdr", "exr", "dds", "ktx",
		"ktx2", "astc", "pkm", "wav", "ogg", "mp3", "glb", "gltf", "fbx", "blend", "obj", "dae", "ttf", "otf", "woff",
		"woff2", "ttc", "otc", "pfb", "pfm", "fnt", "font", "csv" };
	for (const char *e : kExts) {
		if (ext == e) return true;
	}
	return false;
}

EditorFileSystem *efs() {
	EditorInterface *ei = EditorInterface::get_singleton();
	return ei ? ei->get_resource_filesystem() : nullptr;
}

} // namespace

std::string AssetSync::std_of(const String &s) {
	CharString c = s.utf8();
	return std::string(c.get_data(), size_t(c.length()));
}

String AssetSync::str_of(const std::string &s) {
	return String::utf8(s.c_str(), int64_t(s.size()));
}

String AssetSync::global(const String &path) {
	return ProjectSettings::get_singleton()->globalize_path(path);
}

String AssetSync::key_of(const String &path) {
	if (path.ends_with(".import")) return path.substr(0, path.length() - 7);
	if (path.ends_with(".uid")) return path.substr(0, path.length() - 4);
	return path;
}

// A name Windows cannot store, with the reason ("" when it can).
static String windows_name_problem(const String &name) {
	for (const char *c : { "<", ">", "\"", "|", "?", "*" }) {
		if (name.contains(c)) return "its name has one of < > \" | ? * in it, which Windows cannot store";
	}
	// Device names, with any extension. \xC2\xB9 and so on are the superscripts 1, 2, 3.
	static const char *devices[] = { "con", "prn", "aux", "nul", "com0", "com1", "com2", "com3", "com4", "com5", "com6", "com7",
		"com8", "com9", "com\xC2\xB9", "com\xC2\xB2", "com\xC2\xB3", "lpt0", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6",
		"lpt7", "lpt8", "lpt9", "lpt\xC2\xB9", "lpt\xC2\xB2", "lpt\xC2\xB3" };
	String stem = name.get_slice(".", 0).rstrip(" ").to_lower();
	for (const char *d : devices) {
		if (stem == String::utf8(d)) return "its name is reserved on Windows (CON, NUL, COM1 and the like)";
	}
	return String();
}

// The same rules as the server's AssetRules.IsValidPath, checked against one
// table (client/tests/gate/path_rules.json): a file one side refuses never
// sits unshared on the other without a word.
String AssetSync::exclusion_reason(const String &path) {
	if (!path.begins_with("res://")) return "not in the project";
	if (path.utf8().length() > kMaxPathBytes) return "its path is too long";
	String rel = path.substr(6);
	if (rel.is_empty()) return "not a file";
	for (int64_t i = 0; i < rel.length(); i++) {
		char32_t c = rel[i];
		if (c < 0x20 || c == 0x7F) return "its name has a control character in it"; // Windows cannot store these
	}
	if (rel.contains("\\") || rel.contains(":")) return "its name has \\ or : in it";
	// Case-insensitive: on Windows and macOS "Addons/YHDE/..." is the same folder.
	if (rel.to_lower().begins_with("addons/yhde/")) return "skip";
	if (is_imported_output(path)) {
		// A shared import result, one file directly in .godot/imported/.
		String name = rel.get_file();
		if (name != name.strip_edges() || name.ends_with(".")) return "a name in its path starts or ends with a space, or ends with a dot";
		return windows_name_problem(name);
	}
	PackedStringArray parts = rel.split("/");
	for (int64_t i = 0; i < parts.size(); i++) {
		const String &seg = parts[i];
		if (seg.is_empty() || seg == "." || seg == "..") return "its path has an empty, . or .. part";
		// Windows cannot store these.
		if (seg != seg.strip_edges() || seg.ends_with(".")) return "a name in its path starts or ends with a space, or ends with a dot";
		String windows = windows_name_problem(seg);
		if (!windows.is_empty()) return windows;
		if (i + 1 < parts.size() && is_machine_folder(seg)) return "skip"; // .godot, .git, editor folders
	}
	String lower = rel.get_file().to_lower();
	// Per-machine and temporary files (the server refuses them too). On
	// Windows the editor loads a copy of each GDExtension library named
	// ~name.dll next to it; Office and others keep ~ lock files.
	if (lower == ".ds_store" || lower == "thumbs.db" || lower == "desktop.ini" || lower == "override.cfg") return "skip";
	if (lower.begins_with("~")) return "skip";
	if (lower.ends_with(".tmp") || lower.ends_with("~") || lower.ends_with(".swp") || lower.ends_with(".yhde-tmp")) return "skip";
	return String();
}

bool AssetSync::excluded(const String &path) {
	return !exclusion_reason(path).is_empty();
}

bool AssetSync::too_often(Burst &b, double now, double window, int limit) {
	if (now - b.since > window) {
		b.since = now;
		b.count = 0;
	}
	return ++b.count > limit;
}

bool AssetSync::request_editor_scan() {
	EditorFileSystem *fs = efs();
	if (!fs || fs->is_scanning() || now_ - last_editor_scan_ < kEditorScanGap) return false;
	last_editor_scan_ = now_;
	fs->scan();
	return true;
}

PackedStringArray AssetSync::files_in(const String &dir) {
	Ref<DirAccess> d = DirAccess::open(dir);
	if (d.is_null()) return PackedStringArray();
	d->set_include_hidden(true);
	return d->get_files();
}

PackedStringArray AssetSync::dirs_in(const String &dir) {
	Ref<DirAccess> d = DirAccess::open(dir);
	if (d.is_null()) return PackedStringArray();
	d->set_include_hidden(true);
	return d->get_directories();
}

// Whether the editor's FileSystem dock ever lists this folder. It skips
// folders that start with a dot and those with a .gdignore (and all below
// them): waiting for its scan to find one of those waited forever.
static bool editor_indexes(const String &dir) {
	String rel = dir.trim_prefix("res://");
	PackedStringArray parts = rel.split("/", false);
	String at = "res://";
	for (int64_t i = 0; i < parts.size(); i++) {
		if (parts[i].begins_with(".")) return false;
		at = at.path_join(parts[i]);
		if (FileAccess::file_exists(at.path_join(".gdignore"))) return false;
	}
	return true;
}

bool AssetSync::is_machine_folder(const String &name) {
	if (!name.begins_with(".")) return false;
	static const char *kFolders[] = { ".godot", ".import", ".mono", ".git", ".svn", ".hg", ".bzr", ".jj", ".vs", ".vscode",
		".idea", ".fleet", ".gradle", ".cache", ".venv", ".trash", ".trashes", ".fseventsd", ".spotlight-v100",
		".temporaryitems", ".yhde" };
	String lower = name.to_lower();
	for (const char *f : kFolders) {
		if (lower == f) return true;
	}
	return false;
}

const IgnoreRules *AssetSync::ignore_rules_at(const String &dir) {
	auto known = ignore_dirs_.find(dir);
	if (known != ignore_dirs_.end() && !known->second) return nullptr;
	// .yhdeignore has the same rules, read after .gitignore: it can leave out
	// more, or bring back (!) what git leaves out.
	String git = dir.path_join(".gitignore");
	String own = dir.path_join(".yhdeignore");
	if (known == ignore_dirs_.end()) {
		bool has_git = FileAccess::file_exists(git);
		bool has_own = FileAccess::file_exists(own);
		ignore_dirs_[dir] = has_git || has_own;
		if (!has_git && !has_own) {
			ignore_files_.erase(dir);
			return nullptr;
		}
		int64_t mtime = has_git ? int64_t(FileAccess::get_modified_time(git)) : -1;
		int64_t own_mtime = has_own ? int64_t(FileAccess::get_modified_time(own)) : -1;
		IgnoreFile &f = ignore_files_[dir];
		if (f.mtime != mtime || f.own_mtime != own_mtime || f.rules.empty()) {
			f.mtime = mtime;
			f.own_mtime = own_mtime;
			String text = has_git ? FileAccess::get_file_as_string(git) : String();
			if (has_own) text += String("\n") + FileAccess::get_file_as_string(own);
			f.rules.parse(std_of(text));
		}
	}
	auto it = ignore_files_.find(dir);
	return it != ignore_files_.end() && !it->second.rules.empty() ? &it->second.rules : nullptr;
}

bool AssetSync::ignored_one(const String &rel, bool is_dir) {
	// Every folder on the way down can have a .gitignore; a deeper one has
	// the last word. A file in an ignored folder stays ignored, as in git.
	PackedStringArray parts = rel.split("/");
	String dir = "res://";
	int result = 0;
	for (int64_t j = 0; j < parts.size(); j++) {
		if (const IgnoreRules *rules = ignore_rules_at(dir)) {
			std::string sub;
			for (int64_t k = j; k < parts.size(); k++) {
				if (k > j) sub += '/';
				sub += std_of(parts[k]);
			}
			int v = rules->verdict(sub, is_dir);
			if (v != 0) result = v;
		}
		dir = dir.path_join(parts[j]);
	}
	return result == 1;
}

bool AssetSync::ignored(const String &path) {
	if (!path.begins_with("res://") || path == "res://project.godot" || is_imported_output(path)) return false;
	if (path.get_file() == ".gitignore" || path.get_file() == ".yhdeignore") return false;
	String rel = path.substr(6);
	if (rel.is_empty()) return false;
	PackedStringArray parts = rel.split("/");
	String prefix;
	for (int64_t i = 0; i < parts.size(); i++) {
		prefix = i == 0 ? parts[0] : prefix + "/" + parts[i];
		if (ignored_one(prefix, i + 1 < parts.size())) return true;
	}
	return false;
}

String AssetSync::importer_of(const String &source) {
	String file = source + String(".import");
	if (!FileAccess::file_exists(file)) return String();
	Ref<ConfigFile> cf;
	cf.instantiate();
	if (cf->load(file) != OK || !cf->has_section_key("remap", "importer")) return String();
	return String(cf->get_value("remap", "importer", String()));
}

bool AssetSync::is_asset_op(const std::string &type) {
	return type == "RegisterAsset" || type == "UpdateAsset" || type == "MoveAsset" || type == "DeleteAsset";
}

bool AssetSync::protected_from_delete(const String &path) {
	if (path == "res://project.godot") return true;
	return path.to_lower().begins_with("res://addons/yhde/") || path.to_lower() == "res://addons/yhde";
}

bool AssetSync::is_imported_output(const String &path) {
	if (!path.begins_with(kImportedDir)) return false;
	String name = path.substr(String(kImportedDir).length());
	return !name.is_empty() && !name.contains("/") && !name.contains("\\") && !name.begins_with(".") &&
			!name.ends_with(".tmp");
}

PackedStringArray AssetSync::dependencies_of(const Dictionary &payload) {
	PackedStringArray out;
	Variant d = payload.get("d", Variant());
	if (d.get_type() != Variant::ARRAY) return out;
	Array a = d;
	for (int64_t i = 0; i < a.size() && i < kMaxDependencies; i++) {
		if (a[i].get_type() == Variant::STRING) out.push_back(a[i]);
	}
	return out;
}

bool AssetSync::shares_import(const String &source) {
	String ext = source.get_extension().to_lower();
	if (ext != "blend" && ext != "fbx") return false;
	Ref<ConfigFile> cf;
	cf.instantiate();
	if (cf->load(source + String(".import")) != OK) return ext == "blend";
	// Kept as a plain file or skipped: the editor never imports it, so there
	// is no import result to share or to wait for.
	String importer = cf->get_value("remap", "importer", String());
	if (importer == "keep" || importer == "skip") return false;
	// Needs Blender (and gives different results per Blender version).
	if (ext == "blend") return true;
	// FBX goes through the external FBX2glTF tool only when chosen per file.
	return int64_t(cf->get_value("params", "fbx/importer", 0)) == 1;
}

std::vector<String> AssetSync::import_outputs(const String &source) {
	std::vector<String> out;
	Ref<ConfigFile> cf;
	cf.instantiate();
	if (cf->load(source + String(".import")) != OK || !cf->has_section_key("deps", "dest_files")) return out;
	Variant dest = cf->get_value("deps", "dest_files", Array());
	if (dest.get_type() != Variant::PACKED_STRING_ARRAY && dest.get_type() != Variant::ARRAY) return out;
	Array files = dest;
	for (int64_t i = 0; i < files.size(); i++) {
		String f = files[i];
		if (!is_imported_output(f)) continue;
		out.push_back(f);
	}
	// The editor compares this checksum file with the source before deciding
	// to import again: with it, a teammate's editor keeps the shared result.
	String md5 = String(kImportedDir) + source.get_file() + "-" + source.md5_text() + ".md5";
	out.push_back(md5);
	return out;
}

bool AssetSync::is_importable(const String &path) const {
	if (is_sidecar(path) || is_imported_output(path) || is_document_path(path)) return false;
	if (FileAccess::file_exists(path + String(".import"))) {
		String importer = importer_of(path);
		return importer != "keep" && importer != "skip";
	}
	String ext = path.get_extension().to_lower();
	if (!builtin_importable(ext) && !import_exts_.count(ext)) return false;
	// The editor never imports anything in a folder with a .gdignore.
	for (String dir = path.get_base_dir(); dir.begins_with("res://"); dir = dir.get_base_dir()) {
		if (FileAccess::file_exists(dir.path_join(".gdignore"))) return false;
		if (dir == "res://") break;
	}
	return true;
}

std::vector<String> AssetSync::project_dependencies(const String &path) const {
	std::vector<String> out;
	if (path == "res://project.godot") {
		// The main scene, the icon and the autoload scripts go into the log
		// first, so a teammate's editor never points at a file it lacks.
		Ref<ConfigFile> cf;
		cf.instantiate();
		if (cf->load(path) != OK) return out;
		PackedStringArray sections = cf->get_sections();
		for (int64_t i = 0; i < sections.size(); i++) {
			PackedStringArray keys = cf->get_section_keys(sections[i]);
			for (int64_t k = 0; k < keys.size() && int64_t(out.size()) < kMaxDependencies; k++) {
				Variant v = cf->get_value(sections[i], keys[k]);
				if (v.get_type() != Variant::STRING) continue;
				String dep = String(v).trim_prefix("*");
				if (dep.begins_with("uid://")) dep = ResourceUID::uid_to_path(dep);
				if (!dep.begins_with("res://") || dep == path || excluded(dep) || !FileAccess::file_exists(dep)) continue;
				if (std::find(out.begin(), out.end(), dep) == out.end()) out.push_back(dep);
			}
		}
		return out;
	}
	bool imported = FileAccess::file_exists(path + String(".import"));
	if (!is_document_path(path) && !imported) return out;
	ResourceLoader *loader = ResourceLoader::get_singleton();
	if (!loader->exists(path)) return out;
	PackedStringArray raw = loader->get_dependencies(path);
	for (int64_t i = 0; i < raw.size() && int64_t(out.size()) < kMaxDependencies; i++) {
		// 4.x entries look like "uid://abc::Type::res://path" (older: "res://path::Type").
		PackedStringArray parts = raw[i].split("::");
		String dep;
		for (int64_t k = parts.size() - 1; k >= 0; k--) {
			if (parts[k].begins_with("res://")) {
				dep = parts[k];
				break;
			}
		}
		if (dep.is_empty() && parts.size() > 0 && parts[0].begins_with("uid://")) {
			dep = ResourceUID::uid_to_path(parts[0]);
		}
		if (dep.is_empty() || dep == path || excluded(dep) || is_imported_output(dep) || !FileAccess::file_exists(dep)) continue;
		if (std::find(out.begin(), out.end(), dep) == out.end()) out.push_back(dep);
	}
	return out;
}

// State

void AssetSync::configure(const String &state_file) {
	state_file_ = state_file;
	state_.configure(state_file);
	reset();
	dirty_ = false;
}

void AssetSync::reset() {
	log_.clear();
	disk_.clear();
	applied_.clear();
	pending_.clear();
	incoming_.clear();
	refused_.clear();
	deferred_.clear();
	remote_blobs_.clear();
	held_code_.clear();
	unwritten_.clear();
	dirty_ = true;
}

void AssetSync::load() {
	log_.clear();
	disk_.clear();
	applied_.clear();
	held_code_.clear();
	unwritten_.clear();
	state_lost_ = false;
	if (state_file_.is_empty()) return;
	// The file, else the copy kept from the write before it. A file that is
	// there but unreadable (a full disk, a crash while writing) is never taken
	// as "nothing known": every local file would look new.
	Variant data;
	bool usable = state_.load(data, [](const Variant &v) {
		if (v.get_type() != Variant::DICTIONARY) return false;
		Dictionary state = v;
		int64_t version = int64_t(double(state.get("v", 0.0)));
		return version == 1 || version == kStateVersion;
	});
	if (!usable) {
		state_lost_ = state_.exists();
		return;
	}
	Dictionary d = data;
	Dictionary log = d.get("log", Dictionary());
	Array keys = log.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		Array e = log[keys[i]];
		if (e.size() < 3) continue;
		LogEntry l;
		l.hash = std_of(e[0]);
		l.size = int64_t(double(e[1]));
		l.seq = int64_t(double(e[2]));
		log_[String(keys[i])] = l;
		remote_blobs_.insert(l.hash);
	}
	Dictionary applied = d.get("applied", Dictionary());
	keys = applied.keys();
	for (int64_t i = 0; i < keys.size(); i++) applied_[String(keys[i])] = int64_t(double(applied[keys[i]]));
	Dictionary disk = d.get("disk", Dictionary());
	keys = disk.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		Array e = disk[keys[i]];
		if (e.size() < 4) continue;
		DiskEntry de;
		de.hash = std_of(e[0]);
		de.size = int64_t(double(e[1]));
		de.mtime = int64_t(double(e[2]));
		de.base = std_of(e[3]);
		de.seen = e.size() < 5 || bool(e[4]);
		disk_[String(keys[i])] = de;
	}
	Dictionary held = d.get("held", Dictionary());
	keys = held.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		Array e = held[keys[i]];
		if (e.size() < 5) continue;
		HeldCode h;
		h.hash = std_of(e[0]);
		h.size = int64_t(double(e[1]));
		h.seq = int64_t(double(e[2]));
		h.by = e[3];
		h.accepted = bool(e[4]);
		held_code_[String(keys[i])] = h;
	}
	Dictionary unwritten = d.get("unwritten", Dictionary());
	keys = unwritten.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		Array e = unwritten[keys[i]];
		if (e.size() < 4) continue;
		Unwritten u;
		u.hash = std_of(e[0]);
		u.size = int64_t(double(e[1]));
		u.seq = int64_t(double(e[2]));
		u.reason = e[3];
		unwritten_[String(keys[i])] = u;
	}
}

void AssetSync::flush_if_dirty() {
	if (!dirty_ || state_file_.is_empty()) return;
	dirty_ = false;
	Dictionary log;
	for (const auto &kv : log_) {
		Array e;
		e.push_back(str_of(kv.second.hash));
		e.push_back(kv.second.size);
		e.push_back(kv.second.seq);
		log[kv.first] = e;
	}
	Dictionary disk;
	for (const auto &kv : disk_) {
		Array e;
		e.push_back(str_of(kv.second.hash));
		e.push_back(kv.second.size);
		e.push_back(kv.second.mtime);
		e.push_back(str_of(kv.second.base));
		e.push_back(kv.second.seen);
		disk[kv.first] = e;
	}
	Dictionary applied;
	for (const auto &kv : applied_) applied[kv.first] = kv.second;
	Dictionary held;
	for (const auto &kv : held_code_) {
		Array e;
		e.push_back(str_of(kv.second.hash));
		e.push_back(kv.second.size);
		e.push_back(kv.second.seq);
		e.push_back(kv.second.by);
		e.push_back(kv.second.accepted);
		held[kv.first] = e;
	}
	Dictionary unwritten;
	for (const auto &kv : unwritten_) {
		Array e;
		e.push_back(str_of(kv.second.hash));
		e.push_back(kv.second.size);
		e.push_back(kv.second.seq);
		e.push_back(kv.second.reason);
		unwritten[kv.first] = e;
	}
	Dictionary d;
	d["v"] = kStateVersion;
	d["log"] = log;
	d["disk"] = disk;
	d["applied"] = applied;
	d["held"] = held;
	d["unwritten"] = unwritten;
	// A failed write keeps the old file and tries again.
	if (!state_.save(to_json(d))) dirty_ = true;
}

// Lifecycle

void AssetSync::start(const std::string &server_url, const std::string &authorization) {
	stop();
	worker_.start(server_url, authorization);
	active_ = true;
	caught_up_ = false;
	progress_ = false;
	pending_.clear();
	incoming_.clear();
	deferred_.clear();
	scan_running_ = false;
	next_scan_ = 0.0;
	DirAccess::make_dir_recursive_absolute(kIncomingDir);
}

void AssetSync::stop() {
	if (!active_) return;
	worker_.stop();
	active_ = false;
	caught_up_ = false;
	hash_jobs_.clear();
	hashing_.clear();
	hashing_mtime_.clear();
	transfer_jobs_.clear();
	uploading_.clear();
	downloading_.clear();
	to_check_.clear();
	waiting_.clear();
	flush_if_dirty();
}

void AssetSync::set_caught_up() {
	if (caught_up_) return;
	caught_up_ = true;
	next_scan_ = 0.0;
	// Documents opened during catch-up that the log does not know yet.
	std::set<String> deferred;
	deferred.swap(deferred_);
	for (const String &path : deferred) {
		if (log_.count(path) || pending_.count(path) || skipped(path) || !FileAccess::file_exists(path)) continue;
		DiskEntry d;
		if (!hash_now(path, d)) continue;
		disk_[path] = d;
		Dictionary p;
		p["s"] = path;
		p["h"] = str_of(d.hash);
		p["n"] = d.size;
		emit("RegisterAsset", path, p, d.hash, true);
	}
}

// Any file left in this folder or below it (a moved file, a new one)?
static bool has_any_file(const String &dir, int depth = 0) {
	if (!DirAccess::dir_exists_absolute(dir)) return false;
	if (!AssetSync::files_in(dir).is_empty()) return true;
	if (depth > 16) return true;
	PackedStringArray dirs = AssetSync::dirs_in(dir);
	for (int64_t i = 0; i < dirs.size(); i++) {
		if (has_any_file(dir.path_join(dirs[i]), depth + 1)) return true;
	}
	return false;
}

bool AssetSync::is_mass_delete(const std::vector<String> &paths) const {
	size_t count = 0;
	for (const String &p : paths) {
		if (!is_sidecar(p)) count++;
	}
	if (count == 0) return false;
	size_t files = 0;
	for (const auto &kv : log_) {
		if (!is_sidecar(kv.first) && !is_imported_output(kv.first)) files++;
	}
	if (count >= kMassDelete || (count >= kMassDeleteMin && count * 5 > files)) return true;
	// All of an add-on, or all of a top-level folder with more than one file.
	std::map<String, size_t> going;
	for (const String &p : paths) {
		if (is_sidecar(p)) continue;
		PackedStringArray parts = p.substr(6).split("/");
		if (parts.size() < 2) continue;
		String top = parts[0];
		if (top.to_lower() == "addons" && parts.size() >= 3) top = parts[0] + "/" + parts[1];
		going[top]++;
	}
	for (const auto &g : going) {
		String prefix = String("res://") + g.first + "/";
		size_t in_folder = 0;
		for (const auto &kv : log_) {
			if (kv.first.begins_with(prefix) && !is_sidecar(kv.first)) in_folder++;
		}
		bool addon = g.first.to_lower().begins_with("addons/");
		if (g.second == in_folder && (addon || in_folder > 1) && !has_any_file(String("res://") + g.first)) return true;
	}
	return false;
}

void AssetSync::queue_offline_changes() {
	// Files gone while the editor was closed (a branch switch, a moved folder,
	// an unplugged drive) are deleted for the team only after the same check
	// as files that vanish while it runs.
	std::vector<std::pair<String, std::string>> missing;
	for (auto &kv : disk_) {
		const String &path = kv.first;
		DiskEntry &d = kv.second;
		auto l = log_.find(path);
		if (l == log_.end() || d.base.empty() || pending_.count(path) || skipped(path) || held_code_.count(path) || unwritten_.count(path)) continue;
		if (!FileAccess::file_exists(path)) {
			// Never seen here after it was written: it did not really arrive,
			// and the scan fetches it again.
			if (!protected_from_delete(path) && d.seen) missing.emplace_back(path, l->second.hash);
			continue;
		}
		if (int64_t(FileAccess::get_modified_time(path)) == d.mtime && int64_t(FileAccess::get_size(path)) == d.size) continue;
		DiskEntry now;
		if (!hash_now(path, now)) continue;
		now.base = now.hash == d.hash ? d.base : std::string();
		d = now;
		dirty_ = true;
		if (d.hash == l->second.hash || d.base == l->second.hash) continue;
		if (hooks_.is_document && hooks_.is_document(path)) continue;
		Dictionary p;
		p["s"] = path;
		p["h"] = str_of(d.hash);
		p["n"] = d.size;
		p["o"] = str_of(l->second.hash);
		emit("UpdateAsset", path, p, d.hash);
	}
	size_t real = 0;
	std::vector<String> paths;
	for (const auto &m : missing) {
		if (!is_sidecar(m.first)) real++;
		paths.push_back(m.first);
	}
	if (is_mass_delete(paths)) {
		for (const auto &m : missing) held_deletes_.insert(m.first);
		if (hooks_.notice) {
			hooks_.notice(String::num_int64(int64_t(real)) +
							" files are missing since YHDE last ran here. Nothing was deleted for your team: open the YHDE panel to restore them or delete them for everyone.",
					1);
		}
		return;
	}
	for (const auto &m : missing) {
		Dictionary p;
		p["s"] = m.first;
		p["o"] = str_of(m.second);
		emit("DeleteAsset", m.first, p, std::string());
	}
}

bool AssetSync::take_progress() {
	bool p = progress_;
	progress_ = false;
	return p;
}

// Per frame

void AssetSync::process(double now) {
	if (!active_) return;
	now_ = now;
	EditorFileSystem *fs = efs();
	bool busy = fs && (fs->is_scanning() || fs->is_importing());
	bool became_idle = was_busy_ && !busy;
	if (became_idle) {
		progress_ = true; // operations held for the editor's scan can go on
		if (waiting_.empty()) efs_scan_requested_ = false;
	}
	was_busy_ = busy;
	if (retry_when_idle_ && !busy) {
		retry_when_idle_ = false;
		progress_ = true;
	}
	if (!sidecar_wait_.empty()) progress_ = true; // re-check sidecars waiting for their file
	AssetResult r;
	while (worker_.poll(r)) on_result(r, now);

	// Ask which new blobs the server lacks, then upload those.
	if (!to_check_.empty() && now >= next_check_) {
		AssetJob job;
		job.kind = AssetJob::Kind::Missing;
		size_t n = std::min(to_check_.size(), kCheckBatch);
		for (size_t i = 0; i < n; i++) {
			job.hashes.push_back(to_check_[i].first);
			upload_source_[to_check_[i].first] = to_check_[i].second;
		}
		to_check_.erase(to_check_.begin(), to_check_.begin() + long(n));
		transfer_jobs_[worker_.submit(job)] = std::string();
	}

	if (caught_up_) {
		if (!scan_running_ && now >= next_scan_) {
			scan_running_ = true;
			scan_started_ = now;
			scan_dirs_.clear();
			scan_dirs_.push_back("res://");
			scan_seen_.clear();
			ignore_dirs_.clear(); // .gitignore files are looked at again each pass
		}
		if (scan_running_) scan_step(now);
		// Files that were waiting for the editor to import them.
		std::vector<String> waiting;
		for (const auto &kv : waiting_) waiting.push_back(kv.first);
		for (const String &path : waiting) evaluate(path, now, false);
		if (waiting_.empty()) efs_scan_requested_ = false;
	}
	if (!restoring_.empty()) process_restores();
	if (!busy) release_accepted_code();
	// Files that could not be written: again after a while, and whenever the
	// editor has just finished a scan or import (it may have held them open).
	if (!busy && caught_up_ && !unwritten_.empty()) retry_unwritten(became_idle);
}

void AssetSync::scan_step(double now) {
	Time *time = Time::get_singleton();
	uint64_t start = time->get_ticks_usec();
	double unix_now = time->get_unix_time_from_system();
	while (!scan_dirs_.empty() && (time->get_ticks_usec() - start) < uint64_t(kScanBudgetUsec)) {
		String dir = scan_dirs_.back();
		scan_dirs_.pop_back();
		PackedStringArray dirs = dirs_in(dir);
		for (int64_t i = 0; i < dirs.size(); i++) {
			if (is_machine_folder(dirs[i])) continue;
			String sub = dir.path_join(dirs[i]);
			if (sub.to_lower() == "res://addons/yhde") continue;
			// Left out by .gitignore (build output, exports): never walked.
			if (ignored_one(sub.substr(6), true)) continue;
			// Folders with a .gdignore are skipped by the editor; they still
			// belong to the project and are shared.
			scan_dirs_.push_back(sub);
		}
		PackedStringArray files = files_in(dir);
		for (int64_t i = 0; i < files.size(); i++) {
			String path = dir.path_join(files[i]);
			if (path.ends_with(".import")) import_exts_.insert(key_of(path).get_extension().to_lower());
			if (ignored(path)) continue;
			String why = exclusion_reason(path);
			if (!why.is_empty()) {
				// A name the server would refuse: say so once, instead of the
				// file silently never reaching anyone.
				if (why != "skip" && unshareable_.insert(path).second && hooks_.notice) {
					hooks_.notice(path.trim_prefix("res://") + String(" is not shared: ") + why + ". Rename it to share it.", 1);
				}
				continue;
			}
			scan_seen_.insert(path);
			int64_t mtime = int64_t(FileAccess::get_modified_time(path));
			auto known = disk_.find(path);
			if (known != disk_.end() && !known->second.seen && unix_now - double(mtime) >= kSeenAfter) {
				known->second.seen = true;
				dirty_ = true;
			}
			observe(path, int64_t(FileAccess::get_size(path)), mtime, now, unix_now);
		}
	}
	if (scan_dirs_.empty()) finish_pass(now);
}

void AssetSync::finish_pass(double now) {
	scan_running_ = false;
	next_scan_ = now + std::clamp((now - scan_started_) * kScanPauseFactor, kScanInterval, kScanIntervalMax);
	// Known files that are gone. Only a file this editor had with the log's
	// bytes, or made itself, can be deleted from here (assets.md): one it
	// never managed to write is not on this computer yet, not deleted.
	std::vector<String> deletions;
	std::vector<String> gone;
	auto deletable = [&](const String &path) {
		if (held_deletes_.count(path) || protected_from_delete(path) || is_imported_output(path)) return false;
		if (held_code_.count(path) || unwritten_.count(path)) return false; // not written yet: its absence is no deletion
		auto l = log_.find(path);
		auto p = pending_.find(path);
		bool known = l != log_.end() || (p != pending_.end() && !p->second.hash.empty());
		return known && !incoming_.count(key_of(path));
	};
	for (const auto &kv : disk_) {
		if (scan_seen_.count(kv.first) || FileAccess::file_exists(kv.first)) continue;
		gone.push_back(kv.first);
		auto p = pending_.find(kv.first);
		bool proof = (!kv.second.base.empty() && kv.second.seen) || (p != pending_.end() && !p->second.hash.empty());
		if (proof && deletable(kv.first)) deletions.push_back(kv.first);
	}
	// The log has them but this computer does not, and never had them as far
	// as YHDE knows: fetch them again.
	std::vector<String> missing;
	for (const auto &kv : log_) {
		const String &path = kv.first;
		if (scan_seen_.count(path) || is_imported_output(path) || held_code_.count(path) || unwritten_.count(path) || skipped(path)) continue;
		if (incoming_.count(key_of(path)) || pending_.count(path) || restoring_.count(path) || held_deletes_.count(path)) continue;
		if (std::find(deletions.begin(), deletions.end(), path) != deletions.end()) continue;
		if (is_sidecar(path) && !log_.count(key_of(path))) continue;
		// Written without its file, the editor removes it again as an orphan:
		// it comes back with its file, not on its own over and over.
		if (is_sidecar(path) && !FileAccess::file_exists(key_of(path))) continue;
		if (!FileAccess::file_exists(path)) missing.push_back(path);
	}
	// Deletions the log would see. A whole folder vanishing at once is more
	// often a mistake (or a wrong checkout) than a decision: it waits for a
	// person to confirm, instead of emptying everyone's project.
	if (is_mass_delete(deletions)) {
		for (const String &path : deletions) held_deletes_.insert(path);
		if (hooks_.notice) {
			hooks_.notice(String::num_int64(int64_t(held_deletes_.size())) +
							" files disappeared from your project at once. Nothing was deleted for your team yet: open the YHDE panel to restore them or delete them for everyone.",
					1);
		}
	}
	for (const String &path : gone) {
		disk_.erase(path);
		dirty_ = true;
	}
	for (const String &path : deletions) {
		if (!held_deletes_.count(path)) evaluate(path, now, false, 0, Proof::Yes);
	}
	for (const String &path : missing) {
		auto l = log_.find(path);
		note_unwritten(path, l->second.hash, l->second.size, l->second.seq, "it is not on this computer");
	}
	scan_seen_.clear();
}

PackedStringArray AssetSync::held_deletions() const {
	PackedStringArray out;
	for (const String &p : held_deletes_) out.push_back(p);
	return out;
}

void AssetSync::confirm_deletions() {
	std::set<String> held;
	held.swap(held_deletes_);
	for (const String &path : held) evaluate(path, now_, true, 0, Proof::Yes);
}

void AssetSync::restore_deletions() {
	for (const String &path : held_deletes_) {
		auto l = log_.find(path);
		if (l != log_.end() && !FileAccess::file_exists(path)) restoring_[path] = l->second.hash;
	}
	held_deletes_.clear();
}

void AssetSync::process_restores() {
	bool wrote = false;
	for (auto it = restoring_.begin(); it != restoring_.end();) {
		const String path = it->first;
		const std::string hash = it->second;
		auto l = log_.find(path);
		if (FileAccess::file_exists(path) || l == log_.end() || l->second.hash != hash) {
			it = restoring_.erase(it);
			continue;
		}
		// Sidecars go back first, so the editor keeps the file's uid.
		if (!is_sidecar(path) && (restoring_.count(path + String(".import")) || restoring_.count(path + String(".uid")))) {
			++it;
			continue;
		}
		String from;
		bool have = (downloaded_.count(hash) && FileAccess::file_exists(incoming_path(hash))) || local_copy(hash, from);
		if (!have) {
			if (!downloading_.count(hash)) {
				AssetJob job;
				job.kind = AssetJob::Kind::Download;
				job.hash = hash;
				job.size = l->second.size;
				job.file = std_of(global(incoming_path(hash)));
				downloading_.insert(hash);
				transfer_jobs_[worker_.submit(job)] = hash;
			}
			++it;
			continue;
		}
		String failed = write_blob(path, hash, l->second.size);
		if (failed.is_empty()) {
			DiskEntry w;
			hash_now(path, w);
			w.base = hash;
			w.seen = false;
			disk_[path] = w;
			touched_.push_back(path);
			wrote = true;
		} else {
			note_unwritten(path, hash, l->second.size, l->second.seq, failed);
		}
		it = restoring_.erase(it);
	}
	if (wrote) {
		finish_batch();
		if (restoring_.empty() && hooks_.notice) hooks_.notice("Restored the files from the shared project", 0);
	}
}

void AssetSync::observe(const String &path, int64_t size, int64_t mtime, double now, double unix_now) {
	auto d = disk_.find(path);
	bool hot = double(mtime) >= unix_now - kHotSeconds;
	if (d != disk_.end() && d->second.size == size && d->second.mtime == mtime && !hot) {
		if (waiting_.count(path) || !log_.count(path)) evaluate(path, now, false);
		return;
	}
	if (hashing_.count(path)) return;
	hashing_.insert(path);
	hashing_mtime_[path] = mtime;
	AssetJob job;
	job.kind = AssetJob::Kind::Hash;
	job.file = std_of(global(path));
	hash_jobs_[worker_.submit(job)] = path;
}

bool AssetSync::hash_now(const String &path, DiskEntry &out) const {
	if (!FileAccess::file_exists(path)) return false;
	out.hash = std_of(FileAccess::get_sha256(path));
	if (out.hash.size() != 64) return false;
	out.size = int64_t(FileAccess::get_size(path));
	out.mtime = int64_t(FileAccess::get_modified_time(path));
	out.base.clear();
	return true;
}

void AssetSync::on_result(AssetResult &r, double now) {
	if (r.kind == AssetJob::Kind::Hash) {
		auto it = hash_jobs_.find(r.id);
		if (it == hash_jobs_.end()) return;
		String path = it->second;
		hash_jobs_.erase(it);
		hashing_.erase(path);
		int64_t mtime = hashing_mtime_[path];
		hashing_mtime_.erase(path);
		if (!r.ok) return; // gone meanwhile: the next pass notices
		// Written again while it was being hashed (often by this editor applying
		// a teammate's change): the result describes old bytes. The next pass
		// sees the new modification time and hashes again.
		if (int64_t(FileAccess::get_modified_time(path)) != mtime) return;
		DiskEntry &d = disk_[path];
		if (d.hash != r.hash) d.base.clear();
		if (d.hash != r.hash) by_hash_dirty_ = true;
		d.hash = r.hash;
		d.size = r.size;
		d.mtime = mtime;
		dirty_ = true;
		evaluate(path, now, false);
		return;
	}

	auto job = transfer_jobs_.find(r.id);
	if (job != transfer_jobs_.end()) transfer_jobs_.erase(job);

	switch (r.kind) {
		case AssetJob::Kind::Missing: {
			if (!r.ok) {
				// Try the whole batch again a bit later.
				for (const auto &kv : upload_source_) {
					if (!uploading_.count(kv.first) && !remote_blobs_.count(kv.first)) to_check_.emplace_back(kv.first, kv.second);
				}
				upload_source_.clear();
				next_check_ = now + kRetryDelay;
				return;
			}
			std::set<std::string> missing(r.missing.begin(), r.missing.end());
			std::map<std::string, int64_t> partial(r.partial.begin(), r.partial.end());
			for (auto it = upload_source_.begin(); it != upload_source_.end();) {
				const std::string hash = it->first;
				String path = it->second;
				it = upload_source_.erase(it);
				if (!missing.count(hash)) {
					remote_blobs_.insert(hash);
					progress_ = true;
					continue;
				}
				if (uploading_.count(hash)) continue;
				DiskEntry d;
				if (!hash_now(path, d) || d.hash != hash) continue; // changed again: its newer op uploads
				AssetJob up;
				up.kind = AssetJob::Kind::Upload;
				up.file = std_of(global(path));
				up.hash = hash;
				up.size = d.size;
				auto p = partial.find(hash);
				up.offset = p != partial.end() ? p->second : 0;
				uploading_.insert(hash);
				transfer_jobs_[worker_.submit(up)] = hash;
			}
			break;
		}
		case AssetJob::Kind::Upload: {
			uploading_.erase(r.hash);
			if (r.ok) {
				remote_blobs_.insert(r.hash);
				progress_ = true;
				return;
			}
			if (r.transient) {
				String path;
				for (const auto &kv : pending_) {
					if (kv.second.hash == r.hash) path = kv.first;
				}
				if (!path.is_empty()) to_check_.emplace_back(r.hash, path);
				next_check_ = now + kRetryDelay;
				return;
			}
			// The file no longer has these bytes (or the server refuses them):
			// the operation waiting for them can never go out.
			for (auto it = pending_.begin(); it != pending_.end();) {
				if (it->second.hash == r.hash) {
					if (hooks_.drop) hooks_.drop(it->second.ref);
					auto d = disk_.find(it->first);
					if (d != disk_.end()) d->second.mtime = -1; // re-hash
					if (!r.mismatch && hooks_.notice) {
						hooks_.notice(String("Could not upload ") + it->first.get_file() + ": " + str_of(r.error), 2);
						refused_.insert({ it->first, r.hash });
					}
					it = pending_.erase(it);
				} else {
					++it;
				}
			}
			break;
		}
		case AssetJob::Kind::Download: {
			downloading_.erase(r.hash);
			if (r.ok) {
				downloaded_.insert(r.hash);
				progress_ = true;
			} else {
				retry_at_[r.hash] = now + kRetryDelay;
				if (debug_) UtilityFunctions::print("[yhde] download of ", str_of(r.hash).left(8), " failed: ", str_of(r.error));
				if (!r.transient && hooks_.notice) hooks_.notice(String("Download failed: ") + str_of(r.error), 1);
			}
			break;
		}
		default:
			break;
	}
}

// Local changes -> operations

void AssetSync::evaluate(const String &path, double now, bool urgent, int depth, Proof proof) {
	if (!caught_up_ && !urgent) return;
	if (skipped(path)) return;
	// Held code is not written: what is on disk is not this person's edit.
	if (held_code_.count(path)) return;
	// Neither is a file the log's version could not be written over: sending
	// it would put old bytes back over a teammate's work.
	if (unwritten_.count(path)) return;
	// Imported results travel only with their source's .import (evaluate_companion).
	if (is_imported_output(path) && !urgent) return;
	if (incoming_.count(key_of(path))) return; // the log is changing it right now
	if (hashing_.count(path)) return;
	auto d = disk_.find(path);
	auto l = log_.find(path);
	auto p = pending_.find(path);
	bool exists = d != disk_.end() && FileAccess::file_exists(path);

	if (!exists) {
		waiting_.erase(path);
		if (p != pending_.end() && p->second.hash.empty()) return;
		if (l == log_.end() && (p == pending_.end() || p->second.hash.empty())) return;
		// Never delete the add-on or project.godot for everyone, whatever happened here.
		if (protected_from_delete(path) || is_imported_output(path)) return;
		if (held_deletes_.count(path) || restoring_.count(path)) return;
		// The editor removes a .import/.uid whose file is missing: that is not
		// a deletion anyone made. A sidecar's deletion follows its file's.
		if (is_sidecar(path) && !FileAccess::file_exists(key_of(path))) return;
		if (l == log_.end() && p != pending_.end() && !remote_blobs_.count(p->second.hash)) {
			// Made and removed before it was ever shared: nothing to tell anyone.
			if (hooks_.drop) hooks_.drop(p->second.ref);
			pending_.erase(p);
			return;
		}
		if (proof == Proof::Derive) {
			bool had = d != disk_.end() && !d->second.base.empty() && d->second.seen;
			bool made = p != pending_.end() && !p->second.hash.empty();
			proof = had || made ? Proof::Yes : Proof::No;
		}
		if (proof != Proof::Yes) return;
		// It names the bytes it removes: the newest this editor sent, else the
		// log's. The server refuses it when the file has changed since.
		Dictionary payload;
		payload["s"] = path;
		if (p != pending_.end() && !p->second.hash.empty()) {
			payload["o"] = str_of(p->second.hash);
		} else {
			payload["o"] = l != log_.end() ? str_of(l->second.hash) : String();
		}
		emit("DeleteAsset", path, payload, std::string());
		return;
	}
	held_deletes_.erase(path); // it came back

	const DiskEntry &de = d->second;
	if (p != pending_.end()) {
		if (p->second.hash == de.hash) return;
	} else if (l != log_.end() && (l->second.hash == de.hash || (!de.base.empty() && de.base == l->second.hash))) {
		waiting_.erase(path);
		return;
	}
	if (refused_.count({ path, de.hash })) return;
	// A live document's edits travel as operations; its bytes only at birth.
	if (l != log_.end() && hooks_.is_document && is_document_path(path) && hooks_.is_document(path)) return;

	// A file the editor imports is shared once the import is done: the .import
	// (with the uid every editor must use) goes into the log before the file.
	if (needs_import_wait(path, now)) return;
	waiting_.erase(path);

	if (!is_sidecar(path)) {
		// Sidecars go first: .uid before a script, .import before its source.
		for (const char *suffix : { ".uid", ".import" }) {
			String sc = path + String(suffix);
			evaluate_companion(sc, now, depth + 1);
			auto sd = disk_.find(sc);
			if (FileAccess::file_exists(sc) && !log_.count(sc) && !pending_.count(sc) &&
					!(sd != disk_.end() && refused_.count({ sc, sd->second.hash }))) {
				waiting_.emplace(path, now); // shared right after its sidecar
				return;
			}
		}
	}

	// Files this one needs (textures of a model, sub-scenes of a scene) enter
	// the log before it, so a teammate never loads it without them. They are
	// listed in "d": both the send gate and receivers keep that order.
	Array deps;
	if (path.ends_with(".import") && shares_import(key_of(path))) {
		// Tool-made import results (Blender, FBX2glTF) go before the .import
		// that points at them, so teammates never have to import it themselves.
		for (const String &out : import_outputs(key_of(path))) {
			evaluate_companion(out, now, depth + 1);
			if (log_.count(out) || pending_.count(out)) deps.push_back(out);
		}
	} else if (!is_sidecar(path) && !is_imported_output(path)) {
		for (const String &dep : project_dependencies(path)) {
			if (!log_.count(dep) && !pending_.count(dep)) {
				evaluate_companion(dep, now, depth + 1);
				if (!log_.count(dep) && !pending_.count(dep)) {
					if (waiting_.count(dep)) {
						waiting_.emplace(path, now); // still importing: wait with it
						return;
					}
					continue; // cannot be shared (refused, ignored): nothing to wait for
				}
			}
			deps.push_back(dep);
		}
	}
	// A dependency cycle may have shared this file already.
	p = pending_.find(path);
	if (p != pending_.end() && p->second.hash == de.hash) return;
	// An earlier change that never got uploaded is replaced, not chained: its
	// bytes are gone from disk, so it could never be sent (emit drops it).
	if (p != pending_.end() && !p->second.hash.empty() && !remote_blobs_.count(p->second.hash)) p = pending_.end();

	Dictionary payload;
	payload["s"] = path;
	payload["h"] = str_of(de.hash);
	payload["n"] = de.size;
	if (!deps.is_empty()) payload["d"] = deps;
	if (p != pending_.end() && !p->second.hash.empty()) {
		payload["o"] = str_of(p->second.hash);
	} else if (l != log_.end()) {
		payload["o"] = str_of(l->second.hash);
	}
	bool update = l != log_.end() || (p != pending_.end() && !p->second.hash.empty());
	// Something on this computer (an import, a tool script, another program)
	// rewrites each version a teammate sends: sending that back each time
	// would bounce the file between editors without end.
	auto paused = paused_.find(path);
	if (paused != paused_.end()) {
		if (now < paused->second) return;
		paused_.erase(paused);
	}
	auto got = received_at_.find(path);
	if (update && got != received_at_.end() && now - got->second < kEchoWindow && too_often(echoes_[path], now, 60.0, kEchoesPerMinute)) {
		paused_[path] = now + kEchoPause;
		echoes_.erase(path);
		if (hooks_.notice) {
			hooks_.notice(path.trim_prefix("res://") +
							String(" changes again every time a teammate's version arrives, so YHDE stopped sending it for two minutes. Something on this computer rewrites it (an import, a tool script or another program)."),
					1);
		}
		return;
	}
	emit(update ? "UpdateAsset" : "RegisterAsset", path, payload, de.hash);
}

void AssetSync::evaluate_companion(const String &path, double now, int depth) {
	if (depth > 8 || skipped(path) || !FileAccess::file_exists(path)) return;
	// It must be decided now (it goes into the log before the file that needs
	// it), so a background hash of it is replaced by one done here.
	if (hashing_.count(path)) {
		cancel_hash(path);
		disk_.erase(path);
	}
	auto known = disk_.find(path);
	int64_t mtime = int64_t(FileAccess::get_modified_time(path));
	int64_t size = int64_t(FileAccess::get_size(path));
	if (known == disk_.end() || known->second.mtime != mtime || known->second.size != size) {
		DiskEntry sd;
		if (!hash_now(path, sd)) return;
		if (known != disk_.end() && known->second.hash == sd.hash) sd.base = known->second.base;
		disk_[path] = sd;
		dirty_ = true;
	}
	evaluate(path, now, true, depth);
}

bool AssetSync::needs_import_wait(const String &path, double now) {
	if (!is_importable(path)) return false;
	EditorFileSystem *fs = efs();
	bool busy = fs && (fs->is_scanning() || fs->is_importing());
	bool has_import = FileAccess::file_exists(path + String(".import"));
	if (has_import && !busy) return false;
	auto w = waiting_.find(path);
	if (w == waiting_.end()) {
		waiting_[path] = now;
		// A file written by another program (a Blender export, a git pull)
		// while the editor was in the background: ask the editor to look.
		if (!has_import && fs && !busy && !efs_scan_requested_) efs_scan_requested_ = request_editor_scan();
		return true;
	}
	if (!has_import && !busy && now - w->second >= kImportWaitMax) return false; // never imported: share as is
	return true;
}

void AssetSync::emit(const std::string &type, const String &path, const Dictionary &payload, const std::string &blob, bool before_doc) {
	if (!hooks_.emit) return;
	LocalOp op;
	op.type = type;
	op.target = Uuid::from_name(yhde_namespace(), String("file:") + path);
	op.key = "@file";
	op.payload = payload;
	auto old = pending_.find(path);
	if (old != pending_.end() && !old->second.hash.empty() && !remote_blobs_.count(old->second.hash) && hooks_.drop) {
		// Unsent (its bytes were never uploaded): superseded by this one.
		hooks_.drop(old->second.ref);
	}
	// Known as pending before it is queued: queuing may send at once, and the
	// send gate asks about this very file (it must not register it again).
	Pending pe;
	pe.hash = blob;
	pending_[path] = pe;
	Uuid ref = hooks_.emit(std::move(op), blob, before_doc);
	pending_[path].ref = ref;
	if (!blob.empty()) need_blob(blob, path, 0);
}

void AssetSync::need_blob(const std::string &hash, const String &path, int64_t size) {
	if (remote_blobs_.count(hash) || uploading_.count(hash) || upload_source_.count(hash)) return;
	for (const auto &c : to_check_) {
		if (c.first == hash) return;
	}
	to_check_.emplace_back(hash, path);
}

void AssetSync::restore_pending(const std::string &type, const Dictionary &payload, const Uuid &client_op_ref) {
	String path = payload.get("s", String());
	if (path.is_empty()) return;
	Pending pe;
	pe.ref = client_op_ref;
	if (type != "DeleteAsset") pe.hash = std_of(payload.get("h", String()));
	pending_[path] = pe;
	if (!pe.hash.empty() && !remote_blobs_.count(pe.hash)) need_blob(pe.hash, path, 0);
}

void AssetSync::on_rejected(const Dictionary &payload, const Uuid &client_op_ref, const std::string &code) {
	String path = payload.get("s", String());
	auto p = pending_.find(path);
	if (p == pending_.end() || p->second.ref != client_op_ref) return;
	std::string hash = p->second.hash;
	pending_.erase(p);
	if (code == "AlreadyCurrent") {
		// The log already says exactly this: our bytes stand for it.
		auto d = disk_.find(path);
		if (d != disk_.end() && d->second.hash == hash) d->second.base = hash;
		if (!hash.empty() && !log_.count(path)) {
			// The operation that made it so is on its way; until then, know it.
			LogEntry l;
			l.hash = hash;
			l.size = d != disk_.end() ? d->second.size : 0;
			log_[path] = l;
			remote_blobs_.insert(hash);
		}
		dirty_ = true;
		return;
	}
	if (code == "AssetMissing") {
		remote_blobs_.erase(hash); // re-check and re-upload, then send again
		auto d = disk_.find(path);
		if (d != disk_.end()) d->second.mtime = -1;
		return;
	}
	if (code == "Outdated") {
		// A teammate changed, moved or deleted it first. Their version wins;
		// this computer's is kept in the replaced files folder.
		if (!FileAccess::file_exists(path) && hooks_.notice) {
			hooks_.notice(path.trim_prefix("res://") + String(" was changed by a teammate, so it was not deleted."), 1);
		}
		backup(path);
		if (incoming_.count(key_of(path))) return; // their version is on its way and is written as it arrives
		auto l = log_.find(path);
		if (l == log_.end() && !FileAccess::file_exists(path)) return;
		Unwritten u; // written right away by the next retry
		if (l != log_.end()) {
			u.hash = l->second.hash;
			u.size = l->second.size;
			u.seq = l->second.seq;
		}
		u.reason = l != log_.end() ? "a teammate changed it first" : "a teammate deleted it first";
		u.next_try = now_;
		unwritten_[path] = u;
		dirty_ = true;
		return;
	}
	refused_.insert({ path, hash });
	if (hooks_.notice) hooks_.notice(String("The server refused ") + path.get_file(), 1);
}

// Documents

void AssetSync::ensure_registered(const String &path) {
	if (!active_ || skipped(path)) return;
	if (log_.count(path) || pending_.count(path)) return;
	if (!caught_up_) {
		deferred_.insert(path);
		return;
	}
	if (!FileAccess::file_exists(path)) return;
	DiskEntry d;
	if (!hash_now(path, d)) return;
	disk_[path] = d;
	dirty_ = true;
	evaluate(path, now_, true);
}

bool AssetSync::text_base(const String &path, int64_t *seq) const {
	auto l = log_.find(path);
	if (l == log_.end() || incoming_.count(key_of(path)) || pending_.count(path)) return false;
	auto d = disk_.find(path);
	if (d == disk_.end() || !(d->second.hash == l->second.hash || d->second.base == l->second.hash)) return false;
	if (seq) *seq = l->second.seq;
	return true;
}

bool AssetSync::text_exact(const String &path, int64_t *seq) const {
	if (!text_base(path, seq)) return false;
	const DiskEntry &d = disk_.at(path);
	return d.hash == log_.at(path).hash && int64_t(FileAccess::get_modified_time(path)) == d.mtime &&
			int64_t(FileAccess::get_size(path)) == d.size;
}

bool AssetSync::reference_waits(const String &reference, Uuid *pending_ref) {
	if (!active_) return false;
	String path = reference.get_slice("::", 0);
	if (is_imported_output(path) || skipped(path)) return false;
	auto p = pending_.find(path);
	if (p != pending_.end()) {
		if (p->second.hash.empty()) return false; // being deleted: the reference is broken anyway
		if (pending_ref) *pending_ref = p->second.ref;
		return true;
	}
	if (log_.count(path)) return false;
	if (!FileAccess::file_exists(path)) return false; // nothing to share
	if (!caught_up_) return true;                     // the first scan registers it
	if (waiting_.count(path) || hashing_.count(path)) return true;
	// Just made (a texture dropped in and assigned right away): share it now,
	// ahead of the edit that uses it.
	DiskEntry d;
	if (!hash_now(path, d)) return false;
	auto old = disk_.find(path);
	if (old != disk_.end() && old->second.hash == d.hash) d.base = old->second.base;
	disk_[path] = d;
	dirty_ = true;
	evaluate(path, now_, true);
	p = pending_.find(path);
	if (p != pending_.end()) {
		if (pending_ref) *pending_ref = p->second.ref;
		return true;
	}
	return waiting_.count(path) > 0;
}

void AssetSync::cancel_hash(const String &path) {
	if (!hashing_.erase(path)) return;
	hashing_mtime_.erase(path);
	for (auto it = hash_jobs_.begin(); it != hash_jobs_.end();) {
		it = it->second == path ? hash_jobs_.erase(it) : std::next(it);
	}
}

void AssetSync::absorb(const String &path) {
	if (!active_ || excluded(path)) return;
	// A hash still running for this path read the bytes from before this
	// write: its result must not undo what absorb records.
	cancel_hash(path);
	DiskEntry d;
	if (!hash_now(path, d)) return;
	auto l = log_.find(path);
	auto old = disk_.find(path);
	if (l != log_.end()) {
		d.base = l->second.hash;
	} else if (old != disk_.end()) {
		d.base = old->second.base;
	}
	disk_[path] = d;
	dirty_ = true;
}

void AssetSync::editor_saved(const String &path) {
	if (!active_ || skipped(path)) return;
	if (hooks_.is_document && hooks_.is_document(path) && log_.count(path)) {
		absorb(path);
		return;
	}
	DiskEntry d;
	if (!hash_now(path, d)) return;
	auto old = disk_.find(path);
	if (old != disk_.end() && old->second.hash == d.hash) d.base = old->second.base;
	disk_[path] = d;
	dirty_ = true;
	evaluate(path, now_, true);
}

// Incoming

bool AssetSync::stale(const RemoteOp &op) const {
	// Already applied (a re-sync delivers from an older point): applying an
	// old version again would put old bytes back over newer work.
	auto a = applied_.find(String(op.payload.get("s", String())));
	return a != applied_.end() && a->second >= op.seq;
}

void AssetSync::note_committed(const RemoteOp &op) {
	if (stale(op)) return;
	String path = op.payload.get("s", String());
	std::string hash = std_of(op.payload.get("h", String()));
	if (op.type == "DeleteAsset") {
		log_.erase(path);
	} else {
		LogEntry l;
		l.hash = hash;
		l.size = int64_t(double(op.payload.get("n", 0.0)));
		l.seq = op.seq;
		log_[path] = l;
		remote_blobs_.insert(hash);
		if (op.type == "MoveAsset") {
			String from = op.payload.get("f", String());
			log_.erase(from);
			incoming_[key_of(from)]++;
		}
	}
	incoming_[key_of(path)]++;
	dirty_ = true;
}

const std::vector<String> *AssetSync::paths_with(const std::string &hash) {
	// Asked for every file operation waiting to be applied, every frame:
	// going through all files on disk each time froze big projects.
	if (by_hash_dirty_ || by_hash_at_ != now_) {
		by_hash_.clear();
		for (const auto &kv : disk_) by_hash_[kv.second.hash].push_back(kv.first);
		by_hash_at_ = now_;
		by_hash_dirty_ = false;
	}
	auto it = by_hash_.find(hash);
	return it != by_hash_.end() ? &it->second : nullptr;
}

bool AssetSync::local_copy(const std::string &hash, String &from) {
	const std::vector<String> *paths = paths_with(hash);
	if (!paths) return false;
	for (const String &path : *paths) {
		auto d = disk_.find(path);
		if (d == disk_.end() || d->second.hash != hash) continue;
		if (!FileAccess::file_exists(path)) continue;
		if (int64_t(FileAccess::get_modified_time(path)) != d->second.mtime) continue;
		from = path;
		return true;
	}
	return false;
}

String AssetSync::incoming_path(const std::string &hash) const {
	return String(kIncomingDir).path_join(str_of(hash));
}

bool AssetSync::ready(const RemoteOp &op) {
	if (op.own || op.type == "DeleteAsset" || stale(op)) return true;
	EditorFileSystem *fs = efs();
	auto why = [&](const char *reason) {
		if (debug_) UtilityFunctions::print("[yhde] hold #", op.seq, " ", String(op.payload.get("s", String())), ": ", reason);
		return false;
	};
	String path = op.payload.get("s", String());
	std::string hash = std_of(op.payload.get("h", String()));
	if (pending_.count(path)) return true; // ours wins: nothing to write
	if (skipped(path)) return true;
	if (fs && (fs->is_scanning() || fs->is_importing())) {
		// Getting ready meanwhile: its folder is made, so the editor's scan
		// finds all new folders at once, and its bytes are on their way.
		if (!is_imported_output(path)) {
			String dir = path.get_base_dir();
			if (dir != "res://" && !DirAccess::dir_exists_absolute(dir)) DirAccess::make_dir_recursive_absolute(dir);
		}
		if (!hash.empty() && op.type != "MoveAsset" && !have_bytes(hash)) fetch(hash, int64_t(double(op.payload.get("n", 0.0))));
		retry_when_idle_ = true;
		return why(fs->is_scanning() ? "editor scanning" : "editor importing");
	}
	// The editor only takes in files of folders it has scanned (update_file
	// and reimport ignore the rest): make a new folder and let it look first.
	if (fs && !is_imported_output(path)) {
		String dir = path.get_base_dir();
		if (dir != "res://" && fs->get_filesystem_path(dir) == nullptr && editor_indexes(dir)) {
			DirAccess::make_dir_recursive_absolute(dir);
			// Asked again until the editor knows the folder: a request made
			// while another wait was pending used to leave it waiting forever.
			request_editor_scan();
			// A small project's scan can start and finish between two frames:
			// retry on the next idle frame instead of waiting to see it end.
			retry_when_idle_ = true;
			return why("new folder, waiting for the editor's scan");
		}
	}
	// A .import or .uid on disk without its file is an orphan to the editor,
	// which deletes it on its next scan. Write it only when its file can be
	// written right after it (same batch), or once no file is coming.
	if (is_sidecar(path)) {
		String source = key_of(path);
		if (!FileAccess::file_exists(source)) {
			auto l = log_.find(source);
			if (l != log_.end()) {
				if (!have_bytes(l->second.hash)) {
					fetch(l->second.hash, l->second.size);
					return why("sidecar waits for its file's bytes");
				}
			} else {
				auto first = sidecar_wait_.emplace(path, now_).first;
				if (now_ - first->second < kSidecarWait) return why("sidecar waits for its file's operation");
			}
		}
		sidecar_wait_.erase(path);
	}
	if (have_bytes(hash)) return true;
	if (op.type == "MoveAsset") {
		String old = op.payload.get("f", String());
		if (FileAccess::file_exists(old) && std_of(FileAccess::get_sha256(old)) == hash) return true;
	}
	fetch(hash, int64_t(double(op.payload.get("n", 0.0))));
	return why(downloading_.count(hash) ? "downloading" : "download not started");
}

bool AssetSync::have_bytes(const std::string &hash) {
	if (downloaded_.count(hash) && FileAccess::file_exists(incoming_path(hash))) return true;
	String from;
	return local_copy(hash, from);
}

void AssetSync::fetch(const std::string &hash, int64_t size) {
	if (downloading_.count(hash)) return;
	auto retry = retry_at_.find(hash);
	if (retry != retry_at_.end() && now_ < retry->second) return;
	retry_at_.erase(hash);
	AssetJob job;
	job.kind = AssetJob::Kind::Download;
	job.hash = hash;
	job.size = size;
	job.file = std_of(global(incoming_path(hash)));
	downloading_.insert(hash);
	transfer_jobs_[worker_.submit(job)] = hash;
}

void AssetSync::backup(const String &path) {
	if (!FileAccess::file_exists(path)) return;
	String stamp = Time::get_singleton()->get_datetime_string_from_system(true).replace(":", "-");
	String dest = String(kReplacedDir).path_join(stamp).path_join(path.substr(6));
	DirAccess::make_dir_recursive_absolute(dest.get_base_dir());
	DirAccess::copy_absolute(path, dest);
	if (hooks_.notice) {
		hooks_.notice(String("Replaced your local ") + path.get_file() + " with the shared version (your copy is in " + dest.get_base_dir() + ")", 1);
	}
}

void AssetSync::remove_file(const String &path, bool keep_backup) {
	if (!FileAccess::file_exists(path)) return;
	if (keep_backup) backup(path);
	if (OS::get_singleton()->move_to_trash(global(path)) != OK) DirAccess::remove_absolute(path);
	// Drop folders the removal emptied.
	String dir = path.get_base_dir();
	while (dir != "res://" && dir.begins_with("res://") && files_in(dir).is_empty() &&
			dirs_in(dir).is_empty()) {
		if (DirAccess::remove_absolute(dir) != OK) break;
		dir = dir.get_base_dir();
	}
}

String AssetSync::write_blob(const String &path, const std::string &hash, int64_t size) {
	String source;
	String incoming = incoming_path(hash);
	bool from_incoming = downloaded_.count(hash) && FileAccess::file_exists(incoming);
	if (from_incoming) {
		source = incoming;
	} else if (!local_copy(hash, source)) {
		return "its bytes are not here yet";
	}
	if (source == path) return String();
	String dir = path.get_base_dir();
	if (DirAccess::make_dir_recursive_absolute(dir) != OK && !DirAccess::dir_exists_absolute(dir)) {
		return "its folder could not be made";
	}
	String tmp = dir.path_join(String(".") + path.get_file() + ".yhde-tmp");
	Error err = DirAccess::copy_absolute(source, tmp);
	if (err != OK) {
		DirAccess::remove_absolute(tmp);
		return String("the disk may be full or the folder read-only (") + UtilityFunctions::error_string(err) + ")";
	}
	// The old file stays until the new one is in place: a failed write never
	// leaves this computer with neither.
	String old = dir.path_join(String(".") + path.get_file() + ".old.yhde-tmp");
	bool had = FileAccess::file_exists(path);
	if (had && DirAccess::rename_absolute(path, old) != OK) {
		DirAccess::remove_absolute(tmp);
		return "the file is in use or read-only";
	}
	if (DirAccess::rename_absolute(tmp, path) != OK) {
		if (had) DirAccess::rename_absolute(old, path);
		DirAccess::remove_absolute(tmp);
		return "the file is in use or read-only";
	}
	if (had) DirAccess::remove_absolute(old);
	if (from_incoming) used_incoming_.insert(hash);
	by_hash_dirty_ = true;
#ifdef YHDE_DIAGNOSTICS
	if (stop_after_writes_ > 0 && --stop_after_writes_ == 0) std::_Exit(3);
#endif
	return String();
}

void AssetSync::note_unwritten(const String &path, const std::string &hash, int64_t size, int64_t seq, const String &reason) {
	auto it = unwritten_.find(path);
	bool fresh = it == unwritten_.end() || it->second.hash != hash;
	Unwritten &u = unwritten_[path];
	if (fresh) u.tries = 0;
	u.hash = hash;
	u.size = size;
	u.seq = seq;
	u.reason = reason;
	u.tries++;
	u.next_try = now_ + std::min(60.0, double(1 << std::min(u.tries, 6)));
	dirty_ = true;
	if (fresh && hooks_.notice) {
		hooks_.notice(path.trim_prefix("res://") + String(" could not be written here: ") + reason +
						". Nothing was changed for your team, and YHDE keeps trying.",
				1);
	}
}

void AssetSync::retry_unwritten(bool all) {
	bool wrote = false;
	std::vector<String> paths;
	for (const auto &kv : unwritten_) {
		if (all || now_ >= kv.second.next_try) paths.push_back(kv.first);
	}
	for (const String &path : paths) {
		auto it = unwritten_.find(path);
		if (it == unwritten_.end()) continue;
		Unwritten u = it->second;
		if (held_code_.count(path) || pending_.count(path) || incoming_.count(key_of(path))) continue;
		if (u.hash.empty()) {
			remove_file(path, false);
			if (FileAccess::file_exists(path)) {
				note_unwritten(path, u.hash, 0, u.seq, u.reason);
			} else {
				unwritten_.erase(path);
				disk_.erase(path);
				touched_.push_back(path);
				wrote = true;
			}
			continue;
		}
		if (!have_bytes(u.hash)) {
			fetch(u.hash, u.size);
			continue;
		}
		// Sidecars first, so the editor keeps the file's uid.
		if (!is_sidecar(path) && (unwritten_.count(path + String(".import")) || unwritten_.count(path + String(".uid")))) continue;
		String failed = write_blob(path, u.hash, u.size);
		if (!failed.is_empty()) {
			note_unwritten(path, u.hash, u.size, u.seq, failed);
			continue;
		}
		unwritten_.erase(path);
		DiskEntry w;
		hash_now(path, w);
		w.base = u.hash;
		w.seen = false;
		disk_[path] = w;
		touched_.push_back(path);
		if (is_document_path(path)) replaced_.emplace_back(path, u.seq);
		dirty_ = true;
		wrote = true;
	}
	if (wrote) finish_batch();
}

Array AssetSync::unwritten() const {
	Array out;
	for (const auto &kv : unwritten_) {
		Dictionary e;
		e["path"] = kv.first;
		e["reason"] = kv.second.reason;
		e["exists"] = FileAccess::file_exists(kv.first);
		out.push_back(e);
	}
	return out;
}

void AssetSync::keep_local(const String &path) {
	auto it = unwritten_.find(path);
	if (it == unwritten_.end() || !FileAccess::file_exists(path)) return;
	unwritten_.erase(it);
	dirty_ = true;
	DiskEntry d;
	if (!hash_now(path, d)) return;
	disk_[path] = d; // a local change: shared against the log's current version
	evaluate(path, now_, true);
}

bool AssetSync::can_skip_version(const RemoteOp &op) const {
	String path = op.payload.get("s", String());
	return path != "res://project.godot" && !pending_.count(path) && FileAccess::file_exists(path);
}

void AssetSync::skip_version(const RemoteOp &op) {
	if (stale(op)) return;
	String path = op.payload.get("s", String());
	auto it = incoming_.find(key_of(path));
	if (it != incoming_.end() && --it->second <= 0) incoming_.erase(it);
	applied_[path] = op.seq;
	dirty_ = true;
}

void AssetSync::apply(const RemoteOp &op) {
	String path = op.payload.get("s", String());
	String from = op.payload.get("f", String());
	std::string hash = std_of(op.payload.get("h", String()));
	int64_t size = int64_t(double(op.payload.get("n", 0.0)));

	if (stale(op)) return;
	auto done = [&](const String &p) {
		auto it = incoming_.find(key_of(p));
		if (it != incoming_.end() && --it->second <= 0) incoming_.erase(it);
	};
	done(path);
	if (op.type == "MoveAsset") done(from);
	applied_[path] = op.seq;
	if (op.type == "MoveAsset") applied_[from] = op.seq;
	dirty_ = true;

	if (op.own) {
		auto p = pending_.find(path);
		if (p != pending_.end() && p->second.ref == op.client_op_ref) pending_.erase(p);
		if (op.type == "MoveAsset") pending_.erase(from);
		auto d = disk_.find(path);
		if (d != disk_.end() && !hash.empty() && d->second.hash == hash) d->second.base = hash;
		if (op.type == "DeleteAsset" && !FileAccess::file_exists(path)) disk_.erase(path);
		return;
	}
	if (skipped(path)) return;
	if (pending_.count(path)) return; // our own change to it commits after this one
	// Belt and braces (the server refuses these too): never let the log remove
	// the add-on or project.godot from this machine.
	if (op.type == "DeleteAsset" && protected_from_delete(path)) return;
	if (op.type == "MoveAsset" && protected_from_delete(from)) return;

	if (op.type == "DeleteAsset") {
		held_code_.erase(path);
	} else if (needs_approval(path, hash)) {
		bool fresh = !held_code_.count(path);
		HeldCode &h = held_code_[path];
		h.hash = hash;
		h.size = size;
		h.seq = op.seq;
		h.by = op.actor;
		h.accepted = false;
		if (op.type == "MoveAsset") {
			// The old name goes as it would have: only the new one is held.
			held_code_.erase(from);
			auto fd = disk_.find(from);
			if (FileAccess::file_exists(from) && fd != disk_.end() && fd->second.hash == hash) remove_file(from, false);
			disk_.erase(from);
			touched_.push_back(from);
		}
		dirty_ = true;
		if (fresh && hooks_.notice) {
			String who = op.actor.is_empty() ? String("A teammate") : op.actor;
			hooks_.notice(who + String(" sent ") + path.get_file() +
							String(", which can run code in your editor. It is held until you accept it in the YHDE panel."),
					1);
		}
		return;
	} else {
		held_code_.erase(path);
	}

	String from_whom = String(" (#") + String::num_int64(op.seq) + " from " + op.actor + ")";
	String subject;
	if (op.type == "DeleteAsset") {
		auto d = disk_.find(path);
		bool local_change = FileAccess::file_exists(path) &&
				(d == disk_.end() || d->second.base.empty() || int64_t(FileAccess::get_modified_time(path)) != d->second.mtime);
		CrashLog::note(String("Deleting ") + path + from_whom);
		remove_file(path, local_change);
		disk_.erase(path);
		unwritten_.erase(path);
		if (FileAccess::file_exists(path)) {
			// Still here (locked, read-only): it must not come back to the team
			// as a new file. Removed again later.
			note_unwritten(path, std::string(), 0, op.seq, "it could not be deleted here (in use or read-only)");
		}
		touched_.push_back(path);
		subject = String("Deleted ") + path.get_file();
	} else {
		// What is on disk now, and is it something only this editor has?
		DiskEntry current;
		bool exists = FileAccess::file_exists(path);
		auto d = disk_.find(path);
		if (exists) {
			if (d != disk_.end() && d->second.mtime == int64_t(FileAccess::get_modified_time(path)) &&
					d->second.size == int64_t(FileAccess::get_size(path))) {
				current = d->second;
			} else {
				hash_now(path, current);
			}
		}
		if (exists && current.hash == hash) {
			current.base = hash;
			disk_[path] = current;
			unwritten_.erase(path);
		} else {
			bool local_change = exists && (current.base.empty() || d == disk_.end());
			if (path == "res://project.godot" && exists) {
				String incoming = incoming_path(hash);
				String source = incoming;
				if (!(downloaded_.count(hash) && FileAccess::file_exists(incoming)) && !local_copy(hash, source)) return;
				used_incoming_.insert(hash);
				apply_project_settings(source);
				absorb(path);
				auto pe = disk_.find(path);
				if (pe != disk_.end()) pe->second.base = hash;
			} else {
				bool moved = false;
				if (op.type == "MoveAsset" && FileAccess::file_exists(from) && std_of(FileAccess::get_sha256(from)) == hash && !exists) {
					DirAccess::make_dir_recursive_absolute(path.get_base_dir());
					moved = DirAccess::rename_absolute(from, path) == OK;
				}
				if (!moved) {
					if (local_change) backup(path);
					CrashLog::note(String("Writing ") + path + from_whom);
					String failed = write_blob(path, hash, size);
					if (!failed.is_empty()) {
						// Not lost: kept as not written here, tried again, and never
						// taken for a deletion (assets.md).
						if (exists) {
							DiskEntry now;
							if (hash_now(path, now)) {
								now.base = d != disk_.end() && d->second.hash == now.hash ? d->second.base : std::string();
								disk_[path] = now;
							}
						} else {
							disk_.erase(path);
						}
						note_unwritten(path, hash, size, op.seq, failed);
						return;
					}
				}
				unwritten_.erase(path);
				DiskEntry w;
				hash_now(path, w);
				w.base = hash;
				w.seen = false;
				disk_[path] = w;
			}
			touched_.push_back(path);
			received_at_[path] = now_;
			if (is_document_path(path)) replaced_.emplace_back(path, op.seq);
		}
		if (op.type == "MoveAsset") {
			auto fd = disk_.find(from);
			if (FileAccess::file_exists(from) && fd != disk_.end() && fd->second.hash == hash) remove_file(from, false);
			disk_.erase(from);
			touched_.push_back(from);
			subject = String("Moved ") + from.get_file() + String::utf8(" to ") + path.trim_prefix("res://");
		} else {
			subject = String(op.type == "RegisterAsset" ? "Added " : "Updated ") + path.get_file();
		}
	}
	applied_count_++;
	if (hooks_.activity && !is_sidecar(path)) hooks_.activity(op, subject);
}

void AssetSync::apply_project_settings(const String &incoming) {
	ProjectSettings *ps = ProjectSettings::get_singleton();
	auto read = [](const String &file, Dictionary &out) {
		Ref<ConfigFile> cf;
		cf.instantiate();
		if (cf->load(file) != OK) return false;
		PackedStringArray sections = cf->get_sections();
		for (int64_t i = 0; i < sections.size(); i++) {
			if (sections[i].is_empty()) continue; // config_version
			PackedStringArray keys = cf->get_section_keys(sections[i]);
			for (int64_t k = 0; k < keys.size(); k++) out[sections[i] + "/" + keys[k]] = cf->get_value(sections[i], keys[k]);
		}
		return true;
	};
	Dictionary before;
	Dictionary after;
	read("res://project.godot", before);
	if (!read(incoming, after)) return;
	// Settings that only fit the computer they were made on. Which add-ons
	// are enabled is up to each editor, and an editor without Blender (or
	// FBX2glTF) offers to turn that import off: taken over, it would stop
	// .blend import for the whole team.
	auto per_machine = [](const String &name) {
		return name.begins_with("editor_plugins/") || name.begins_with("filesystem/import/blender/enabled") ||
				name.begins_with("filesystem/import/fbx2gltf/enabled");
	};
	// Settings the editor reads only when it starts.
	std::set<String> restart;
	TypedArray<Dictionary> props = ps->get_property_list();
	for (int64_t i = 0; i < props.size(); i++) {
		Dictionary prop = props[i];
		if (int64_t(prop.get("usage", 0)) & PROPERTY_USAGE_RESTART_IF_CHANGED) restart.insert(String(prop.get("name", String())));
	}
	PackedStringArray needs_restart;
	auto note_restart = [&](const String &name) {
		String base = name.get_slice(".", 0); // feature overrides: rendering/.../driver.windows
		bool known = name.begins_with("autoload/") || name.begins_with("xr/") || name.begins_with("rendering/renderer/") ||
				name.begins_with("rendering/rendering_device/") || name == "physics/3d/physics_engine" || name == "physics/2d/physics_engine";
		if ((known || restart.count(name) || restart.count(base)) && needs_restart.size() < 4) needs_restart.push_back(base);
	};
	Array keys = after.keys();
	PackedStringArray autoloads;
	for (int64_t i = 0; i < keys.size(); i++) {
		String name = keys[i];
		if (per_machine(name)) continue;
		Variant v = after[keys[i]];
		if (!before.has(name) || before[name] != v) {
			ps->set_setting(name, v);
			if (name.begins_with("autoload/")) autoloads.push_back(name.trim_prefix("autoload/"));
			if (!before.has(name) || String(before[name]) != String(v)) note_restart(name);
		}
	}
	// An autoload is not held (project.godot is applied as it comes, see
	// security.md), but its script runs when the game is played: say so.
	if (!autoloads.is_empty() && hooks_.notice) {
		hooks_.notice(String("A teammate changed the project's autoloads (") + String(", ").join(autoloads) +
						"). Their scripts run when you press Play: check them if you don't know this change.",
				1);
	}
	keys = before.keys();
	for (int64_t i = 0; i < keys.size(); i++) {
		String name = keys[i];
		if (after.has(name) || per_machine(name)) continue;
		note_restart(name);
		if (ps->property_can_revert(name)) {
			ps->set_setting(name, ps->property_get_revert(name));
		} else {
			ps->set_setting(name, Variant());
		}
	}
	ps->save();
	if (!needs_restart.is_empty() && hooks_.notice) {
		hooks_.notice(String("A teammate changed project settings that take effect when the editor starts again (") + String(", ").join(needs_restart) +
						"). Save your work and restart the editor (Project > Reload Current Project).",
				1);
	}
}

void AssetSync::finish_batch() {
	if (touched_.empty() && replaced_.empty()) {
		for (const std::string &h : used_incoming_) {
			DirAccess::remove_absolute(incoming_path(h));
			downloaded_.erase(h);
		}
		used_incoming_.clear();
		return;
	}
	EditorFileSystem *fs = efs();
	std::set<String> sources;
	// Which source each shared import result belongs to, read once per batch.
	std::map<String, String> output_source;
	bool outputs_read = false;
	for (const String &p : touched_) {
		if (p == "res://project.godot") continue;
		if (is_imported_output(p)) {
			// A shared import result arrived: finish its source with it.
			if (!outputs_read) {
				outputs_read = true;
				for (const auto &kv : log_) {
					if (!kv.first.ends_with(".import")) continue;
					String ext = key_of(kv.first).get_extension().to_lower();
					if ((ext != "blend" && ext != "fbx") || !shares_import(key_of(kv.first))) continue;
					for (const String &out : import_outputs(key_of(kv.first))) output_source[out] = key_of(kv.first);
				}
			}
			auto src = output_source.find(p);
			if (src != output_source.end()) sources.insert(src->second);
			continue;
		}
		sources.insert(key_of(p));
	}
	PackedStringArray reimport;
	std::vector<String> prebuilt;
	if (fs) {
		for (const String &s : sources) {
			if (s.begins_with("res://.")) continue;
			fs->update_file(s);
			if (!FileAccess::file_exists(s) || !FileAccess::file_exists(s + String(".import"))) continue;
			// Kept as a plain file or skipped: there is nothing to import.
			String importer = importer_of(s);
			if (importer == "keep" || importer == "skip") continue;
			// The import result came with it (a .blend imported by a teammate
			// with Blender): use it as is, exactly like theirs.
			if (shares_import(s)) {
				bool complete = true;
				bool coming = false;
				for (const String &out : import_outputs(s)) {
					if (!FileAccess::file_exists(out)) {
						complete = false;
						coming = coming || log_.count(out) > 0;
					}
				}
				if (complete) {
					prebuilt.push_back(s);
					continue;
				}
				// Its import result is still on the way: importing now would
				// need Blender; the result's arrival finishes it (below).
				if (coming) continue;
			}
			// Only imports of the same bytes count: new versions of a texture
			// someone keeps painting are imported every time.
			Burst &b = reimports_[s];
			auto bytes = disk_.find(s);
			std::string hash = bytes != disk_.end() ? bytes->second.hash : std::string();
			if (reimported_hash_[s] != hash) {
				reimported_hash_[s] = hash;
				b = Burst();
			}
			if (too_often(b, now_, 60.0, kReimportsPerMinute)) {
				if (b.count == kReimportsPerMinute + 1 && hooks_.notice) {
					hooks_.notice(s.trim_prefix("res://") +
									String(" was imported again and again, so YHDE stopped asking the editor to import it for a minute. Check its import settings (and that Blender is set up, for a .blend)."),
							1);
				}
				continue;
			}
			reimport.push_back(s);
		}
		// Godot imports in dependency order (textures before the models and
		// scenes that use them) within one call.
		if (!reimport.is_empty()) {
			CrashLog::note(String("Importing ") + String::num_int64(reimport.size()) + " files: " + reimport[0] + (reimport.size() > 1 ? String(" ...") : String()), true);
			fs->reimport_files(reimport);
		}
	}
	for (const String &s : prebuilt) {
		ResourceLoader *loader = ResourceLoader::get_singleton();
		if (loader->has_cached(s)) loader->load(s, "", ResourceLoader::CACHE_MODE_REPLACE);
	}
	// Importing rewrites .import files (and may create .uid files): those are
	// consequences of what arrived, not edits made here.
	for (const String &s : sources) {
		for (const char *suffix : { ".import", ".uid" }) {
			String sc = s + String(suffix);
			if (FileAccess::file_exists(sc)) absorb(sc);
		}
	}
	// Reload what the editor already has in memory.
	ResourceLoader *loader = ResourceLoader::get_singleton();
	bool scripts = false;
	for (const String &s : sources) {
		if (!FileAccess::file_exists(s) || is_document_path(s) || FileAccess::file_exists(s + String(".import"))) continue;
		if (!loader->has_cached(s)) continue;
		Ref<Resource> cached = loader->get_cached_ref(s);
		Ref<Resource> fresh = loader->load(s, "", ResourceLoader::CACHE_MODE_IGNORE);
		if (cached.is_null() || fresh.is_null()) continue;
		Ref<Script> script = cached;
		Ref<Script> fresh_script = fresh;
		if (script.is_valid() && fresh_script.is_valid()) {
			CrashLog::note(String("Reloading script ") + s, true);
			script->set_source_code(fresh_script->get_source_code());
			script->reload(true);
			scripts = true;
		} else if (cached->get_class() == fresh->get_class()) {
			CrashLog::note(String("Reloading ") + s, true);
			cached->copy_from_resource(fresh);
			cached->emit_changed();
		}
	}
	if (scripts || !sources.empty()) {
		EditorInterface *ei = EditorInterface::get_singleton();
		if (ScriptEditor *se = ei ? ei->get_script_editor() : nullptr) se->reload_open_files();
	}
	std::vector<std::pair<String, int64_t>> replaced;
	replaced.swap(replaced_);
	for (const auto &r : replaced) {
		if (hooks_.replaced) hooks_.replaced(r.first, r.second);
	}
	std::vector<String> released;
	released.swap(released_);
	for (const String &path : released) {
		if (hooks_.code_arrived) hooks_.code_arrived(path);
	}
	touched_.clear();
	for (const std::string &h : used_incoming_) {
		DirAccess::remove_absolute(incoming_path(h));
		downloaded_.erase(h);
	}
	used_incoming_.clear();
	if (applied_count_ > 0 && hooks_.notice && applied_count_ >= 5) {
		hooks_.notice(String("Received ") + String::num_int64(applied_count_) + " file changes", 0);
	}
	applied_count_ = 0;
	dirty_ = true;
}

// Code from others

bool AssetSync::is_native_or_build_file(const String &path) {
	String lower = path.to_lower();
	// Bundles (macOS frameworks, apps) are folders: everything inside counts.
	for (const char *bundle : { ".framework/", ".xcframework/", ".app/", ".bundle/" }) {
		if (lower.contains(bundle)) return true;
	}
	String file = lower.get_file();
	if (file.contains(".so.")) return true; // libfoo.so.1
	static const char *exts[] = { "gdextension", "dll", "so", "dylib", "exe", "com", "msi", "bat", "cmd", "ps1", "sh",
		"command", "csproj", "fsproj", "vbproj", "props", "targets", "sln", "jar" };
	String ext = file.get_extension();
	for (const char *e : exts) {
		if (ext == e) return true;
	}
	return false;
}

namespace {

bool is_ident_char(char c) {
	return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// C# [Tool] in any spelling the compiler accepts: [Tool], [ Tool ],
// [Tool()], [ToolAttribute], [Godot.Tool], [global::Godot.Tool],
// [Other, Tool]. Whitespace and newlines may sit between the parts.
bool has_csharp_tool_attribute(const std::string &text) {
	size_t pos = 0;
	while ((pos = text.find("Tool", pos)) != std::string::npos) {
		size_t at = pos;
		pos += 4;
		if (at > 0 && is_ident_char(text[at - 1])) continue;
		size_t end = at + 4;
		if (text.compare(end, 9, "Attribute") == 0) end += 9;
		if (end < text.size() && is_ident_char(text[end])) continue;
		size_t before = at;
		while (before > 0 && std::isspace(static_cast<unsigned char>(text[before - 1]))) before--;
		if (before == 0) continue;
		char c = text[before - 1];
		if (c == '[' || c == ',' || c == '.' || c == ':') return true;
	}
	return false;
}

// Searches a stream for `marker` one chunk at a time; `window` carries the
// tail of the previous chunk so a marker split between two is still found.
bool find_in_chunk(std::string &window, const uint8_t *data, size_t size, const std::string &marker) {
	window.append(reinterpret_cast<const char *>(data), size);
	if (window.find(marker) != std::string::npos) return true;
	if (window.size() > marker.size()) window.erase(0, window.size() - marker.size());
	return false;
}

// A compressed binary resource ("RSCC", what the editor writes for a .res saved
// with compression): mode, block size and total size, the compressed size of
// every block, then the blocks, each compressed on its own. They are unpacked
// one at a time and searched like plain bytes. Returns false for a file that
// does not read back as one (it is held, as anything that cannot be checked).
bool search_compressed_resource(const Ref<FileAccess> &f, const std::string &marker, bool &found) {
	found = false;
	f->seek(4);
	const int64_t mode = f->get_32();
	const int64_t block_size = f->get_32();
	const int64_t total = f->get_32();
	if (mode < FileAccess::COMPRESSION_FASTLZ || mode > FileAccess::COMPRESSION_BROTLI || block_size <= 0 ||
			block_size > (64 << 20)) {
		return false;
	}
	const int64_t count = total / block_size + 1;
	if (count > (int64_t(f->get_length()) - 16) / 4 + 1) return false;
	std::vector<int64_t> sizes(size_t(count), 0);
	for (int64_t &size : sizes) {
		size = f->get_32();
		if (size > block_size * 2 + 4096) return false;
	}
	std::string window;
	for (int64_t i = 0; i < count; i++) {
		PackedByteArray packed = f->get_buffer(sizes[size_t(i)]);
		if (packed.size() != sizes[size_t(i)]) return false;
		const int64_t plain = i == count - 1 ? total % block_size : block_size;
		if (plain == 0) continue;
		PackedByteArray block = packed.decompress(plain, mode);
		if (block.size() != plain) return false;
		if (find_in_chunk(window, block.ptr(), size_t(block.size()), marker)) {
			found = true;
			return true;
		}
	}
	return true;
}

} // namespace

bool AssetSync::may_run_in_editor(const String &path, const String &bytes_file) {
	String ext = path.get_extension().to_lower();
	// Tokenized GDScript cannot be searched as text.
	if (ext == "gdc") return true;
	bool gdscript = ext == "gd";
	bool csharp = ext == "cs";
	bool resource_ext = ext == "tscn" || ext == "tres" || ext == "scn" || ext == "res";
	Ref<FileAccess> f = FileAccess::open(bytes_file, FileAccess::READ);
	if (f.is_null()) return gdscript || csharp || resource_ext; // cannot tell: hold anything that may be code
	if (csharp) {
		// C# files are small; one too big to read whole is held.
		const int64_t max_cs = 8 << 20;
		if (int64_t(f->get_length()) > max_cs) return true;
		PackedByteArray all = f->get_buffer(int64_t(f->get_length()));
		std::string text(reinterpret_cast<const char *>(all.ptr()), size_t(all.size()));
		return has_csharp_tool_attribute(text);
	}
	// Godot loads a resource by what it is, not by its name, and many resource
	// types have their own extension (.material, .theme, .anim ...). So any
	// file with a resource header is checked, whatever it is called.
	PackedByteArray head = f->get_buffer(4);
	bool rscc = head.size() == 4 && head[0] == 'R' && head[1] == 'S' && head[2] == 'C' && head[3] == 'C';
	bool rsrc = head.size() == 4 && head[0] == 'R' && head[1] == 'S' && head[2] == 'R' && head[3] == 'C';
	bool text_resource = head.size() == 4 && head[0] == '[' && head[1] == 'g' && head[2] == 'd' && head[3] == '_';
	// @tool scripts (also built into scenes and resources) run inside the editor.
	const std::string marker = "@tool";
	// A compressed binary resource is checked unpacked. Terrain, navigation
	// and baked data are often saved like that and are rarely code; holding
	// them all kept a level's data from teammates until someone accepted it.
	if (rscc) {
		bool found = false;
		return !search_compressed_resource(f, marker, found) || found;
	}
	if (!(gdscript || resource_ext || rsrc || text_resource)) return false;
	f->seek(0);
	const int64_t chunk = 1 << 20;
	std::string window;
	while (!f->eof_reached()) {
		PackedByteArray buf = f->get_buffer(chunk);
		if (buf.is_empty()) break;
		if (find_in_chunk(window, buf.ptr(), size_t(buf.size()), marker)) return true;
	}
	return false;
}

bool AssetSync::needs_approval(const String &path, const std::string &hash) {
	if (trust_code_ || path == "res://project.godot" || is_sidecar(path) || is_imported_output(path)) return false;
	bool native = is_native_or_build_file(path);
	String ext = path.get_extension().to_lower();
	bool script_like = ext == "gd" || ext == "gdc" || ext == "cs" || ext == "tscn" || ext == "tres" || ext == "scn" || ext == "res";
	// The same bytes are already code in this project (a move, a copy, an
	// update that was undone): nothing new runs. A copy that is harmless
	// where it is (a .txt) does not count, or renaming it would slip through.
	if (const std::vector<String> *same = paths_with(hash)) {
		std::vector<String> copies = *same;
		for (const String &other : copies) {
			auto d = disk_.find(other);
			if (d == disk_.end() || d->second.hash != hash || held_code_.count(other) || !FileAccess::file_exists(other)) continue;
			if (int64_t(FileAccess::get_modified_time(other)) != d->second.mtime) continue;
			if (is_native_or_build_file(other) || may_run_in_editor(other, other)) return false;
		}
	}
	if (native) return true;
	// Every other file is looked at: what decides is its content (a resource
	// header), not its extension.
	String incoming = incoming_path(hash);
	String bytes;
	if (downloaded_.count(hash) && FileAccess::file_exists(incoming)) {
		bytes = incoming;
	} else if (!local_copy(hash, bytes)) {
		// Cannot look inside. A file that may be code is held; for the rest the
		// write needs these same bytes, so nothing is written either.
		return script_like;
	}
	return may_run_in_editor(path, bytes);
}

void AssetSync::release_accepted_code() {
	bool wrote = false;
	for (auto it = held_code_.begin(); it != held_code_.end();) {
		const String path = it->first;
		HeldCode &h = it->second;
		if (!h.accepted && !trust_code_) {
			++it;
			continue;
		}
		auto l = log_.find(path);
		if (l == log_.end() || l->second.hash != h.hash) {
			it = held_code_.erase(it); // the log moved on: its own operation decides
			dirty_ = true;
			continue;
		}
		// Its .uid/.import went ahead of it and the editor may have removed
		// them as orphans: they come back with it, or the uid would change.
		std::vector<String> sidecars;
		for (const char *suffix : { ".uid", ".import" }) {
			String sc = path + String(suffix);
			auto sl = log_.find(sc);
			if (sl == log_.end()) continue;
			if (FileAccess::file_exists(sc) && std_of(FileAccess::get_sha256(sc)) == sl->second.hash) continue;
			sidecars.push_back(sc);
		}
		bool missing = false;
		if (!have_bytes(h.hash)) {
			fetch(h.hash, h.size);
			missing = true;
		}
		for (const String &sc : sidecars) {
			const LogEntry &sl = log_[sc];
			if (!have_bytes(sl.hash)) {
				fetch(sl.hash, sl.size);
				missing = true;
			}
		}
		if (missing) {
			++it;
			continue;
		}
		for (const String &sc : sidecars) {
			const LogEntry &sl = log_[sc];
			if (!write_blob(sc, sl.hash, sl.size).is_empty()) continue;
			DiskEntry sw;
			hash_now(sc, sw);
			sw.base = sl.hash;
			sw.seen = false;
			disk_[sc] = sw;
			touched_.push_back(sc);
		}
		auto d = disk_.find(path);
		bool exists = FileAccess::file_exists(path);
		bool local_change = exists && (d == disk_.end() || d->second.base.empty() ||
											  int64_t(FileAccess::get_modified_time(path)) != d->second.mtime);
		if (local_change) backup(path);
		if (!write_blob(path, h.hash, h.size).is_empty()) {
			++it;
			continue;
		}
		DiskEntry w;
		hash_now(path, w);
		w.base = h.hash;
		w.seen = false;
		disk_[path] = w;
		touched_.push_back(path);
		if (is_document_path(path)) replaced_.emplace_back(path, h.seq);
		released_.push_back(path);
		applied_count_++;
		it = held_code_.erase(it);
		dirty_ = true;
		wrote = true;
	}
	if (wrote) {
		finish_batch();
		progress_ = true; // scene edits waiting for this code can go on
	}
}

Array AssetSync::held_code() const {
	Array out;
	for (const auto &kv : held_code_) {
		if (kv.second.accepted) continue;
		Dictionary d;
		d["path"] = kv.first;
		d["by"] = kv.second.by;
		out.push_back(d);
	}
	return out;
}

PackedStringArray AssetSync::held_code_paths() const {
	PackedStringArray out;
	for (const auto &kv : held_code_) out.push_back(kv.first);
	return out;
}

void AssetSync::accept_code() {
	for (auto &kv : held_code_) kv.second.accepted = true;
	dirty_ = true;
	progress_ = true;
}

void AssetSync::set_trust_code(bool on) {
	trust_code_ = on;
	if (on) accept_code();
}

// UI

Dictionary AssetSync::status() const {
	Dictionary d;
	AssetWorker::Progress p = worker_.progress();
	d["active"] = active_;
	d["uploads"] = p.uploads + int64_t(to_check_.size());
	d["downloads"] = p.downloads;
	d["bytes_done"] = p.bytes_done;
	d["bytes_total"] = p.bytes_total;
	d["waiting"] = int64_t(pending_.size());
	d["importing"] = int64_t(waiting_.size());
	d["files"] = int64_t(log_.size());
	d["held_deletes"] = int64_t(held_deletes_.size());
	d["held_code"] = int64_t(held_code_.size());
	d["restoring"] = int64_t(restoring_.size());
	d["unwritten"] = int64_t(unwritten_.size());
	return d;
}

} // namespace yhde
