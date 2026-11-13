#pragma once
// Native LVCE project format (spec 16.1): versioned, UTF-8 JSON.
//
// Holds the project model and its non-destructive overrides. Does NOT yet hold source files,
// phonemization settings, editor state or phoneme/expression data (those model parts do not
// exist yet); the format is versioned so they can be added with migrations. Caches and render
// output are never part of a project file.
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <lvce/core/model.hpp>
#include <lvce/project/json.hpp>

namespace lvce::project {

inline constexpr int kFormatVersion = 1;
inline constexpr std::string_view kFormatName = "lvce-project";

struct ProjectDocument {
  core::Project project;
  core::OverrideSet overrides;
};

struct LoadError {
  enum class Kind {
    Io,                 // file could not be read
    Syntax,             // not valid JSON
    NotAProject,        // valid JSON, but not an LVCE project
    UnsupportedVersion, // written by a newer LVCE (or an invalid version)
    Invalid             // an LVCE project with malformed or inconsistent content
  };
  Kind kind = Kind::Invalid;
  std::string message;
};

struct LoadedProject {
  ProjectDocument document;
  // Fields this version does not understand. They are NOT preserved on save, so the caller
  // should tell the user rather than let them be dropped silently.
  std::vector<std::string> warnings;
  // Model problems found in the loaded data (e.g. duplicate identities). Non-fatal so the user
  // can still open and repair the project.
  std::vector<core::ModelDiagnostic> diagnostics;
};

// Deterministic: the same document always yields the same text.
[[nodiscard]] std::expected<std::string, std::string> serialize(const ProjectDocument& doc);
[[nodiscard]] std::expected<LoadedProject, LoadError> deserialize(std::string_view text);

// Writes to a temporary file next to the target and renames it into place, so a crash or full
// disk cannot leave a truncated project behind.
[[nodiscard]] std::expected<void, std::string> save_project(const std::filesystem::path& path,
                                                            const ProjectDocument& doc);
[[nodiscard]] std::expected<LoadedProject, LoadError> load_project(const std::filesystem::path& path);

// Upgrades an older document in place. table[i] upgrades version i+1 to i+2 and must not touch
// the "version" member (this function advances it). Exposed so the mechanism can be tested
// before a real migration exists.
using Migration = std::expected<void, std::string> (*)(Json& document);
[[nodiscard]] std::expected<void, std::string> run_migrations(Json& document, int from_version,
                                                              int to_version,
                                                              std::span<const Migration> table);

}  // namespace lvce::project
