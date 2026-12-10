#include "rules/legal_file_extensions.h"

#include <Surelog/Common/FileSystem.h>
#include <Surelog/Design/Design.h>
#include <Surelog/Design/FileContent.h>
#include <Surelog/ErrorReporting/ErrorContainer.h>
#include <Surelog/SourceCompile/SymbolTable.h>

#include <array>
#include <cctype>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "main/lint_rules.h"
#include "utils/location_utils.h"

namespace SL = SURELOG;

namespace {

constexpr std::array<std::string_view, 2> kAllowedExtensions{".sv", ".svh"};

auto IsExtensionAllowed(std::string_view extension) -> bool {
  for (std::string_view allowed : kAllowedExtensions) {
    if (extension == allowed) {
      return true;
    }
  }
  return false;
}

auto GetLowercaseExtension(const std::filesystem::path& filePath)
    -> std::string {
  std::string extension = filePath.extension().string();
  for (char& symbol : extension) {
    symbol =
        static_cast<char>(std::tolower(static_cast<unsigned char>(symbol)));
  }
  return extension;
}

}  // namespace

void CheckLegalFileExtensions(SL::Design* design, SL::ErrorContainer* errors,
                              SL::SymbolTable* symbols) {
  if (design == nullptr || errors == nullptr || symbols == nullptr) {
    return;
  }

  SL::FileSystem* const fileSystem = SL::FileSystem::getInstance();
  if (fileSystem == nullptr) {
    return;
  }

  struct FileInfo {
    const SL::FileContent* content = nullptr;
  };

  std::map<std::string, FileInfo> files;
  const auto collectFiles = [&](const auto& contents) {
    for (const auto& [fileId, content] : contents) {
      if (!fileId || content == nullptr || !content->getRootNode()) {
        continue;
      }

      std::string path(fileSystem->toPath(fileId));
      if (!path.empty()) {
        files.try_emplace(std::move(path), FileInfo{content});
      }
    }
  };

  collectFiles(design->getAllPPFileContents());
  collectFiles(design->getAllFileContents());

  for (const auto& [path, file] : files) {
    const std::string extension =
        GetLowercaseExtension(std::filesystem::path{path});
    if (!IsExtensionAllowed(extension)) {
      ReportError(file.content, file.content->getRootNode(), extension,
                  verihogg_lint::LINT_ILLEGAL_FILE_EXTENSION, errors, symbols);
    }
  }
}
