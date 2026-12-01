#include "rules/file_encoding_must_be_same.h"

#include <Surelog/Common/FileSystem.h>
#include <Surelog/Common/PathId.h>
#include <Surelog/Design/Design.h>
#include <Surelog/Design/FileContent.h>
#include <Surelog/ErrorReporting/Error.h>
#include <Surelog/ErrorReporting/ErrorContainer.h>
#include <Surelog/SourceCompile/SymbolTable.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "main/lint_rules.h"

namespace SL = SURELOG;

namespace {

enum class Encoding : unsigned char {
  kUtf8,
  kUtf16Le,
  kUtf16Be,
  kUtf32Le,
  kUtf32Be,
  kUnknown
};

constexpr unsigned char kAsciiMax = 0x7FU;
constexpr unsigned char kUtf8TwoByteLeadMin = 0xC2U;
constexpr unsigned char kUtf8TwoByteLeadMax = 0xDFU;
constexpr unsigned char kUtf8ThreeByteLeadMin = 0xE0U;
constexpr unsigned char kUtf8ThreeByteLeadMax = 0xEFU;
constexpr unsigned char kUtf8FourByteLeadMin = 0xF0U;
constexpr unsigned char kUtf8FourByteLeadMax = 0xF4U;

constexpr std::uint32_t kUtf8TwoBytePayloadMask = 0x1FU;
constexpr std::uint32_t kUtf8ThreeBytePayloadMask = 0x0FU;
constexpr std::uint32_t kUtf8FourBytePayloadMask = 0x07U;

constexpr std::uint32_t kUtf8TwoByteMinCodePoint = 0x80U;
constexpr std::uint32_t kUtf8ThreeByteMinCodePoint = 0x800U;
constexpr std::uint32_t kUtf8FourByteMinCodePoint = 0x10000U;

constexpr std::size_t kUtf8TwoByteExtra = 1;
constexpr std::size_t kUtf8ThreeByteExtra = 2;
constexpr std::size_t kUtf8FourByteExtra = 3;

constexpr unsigned char kContinuationMin = 0x80U;
constexpr unsigned char kContinuationMax = 0xBFU;
constexpr std::uint32_t kContinuationPayloadMask = 0x3FU;
constexpr unsigned kContinuationShift = 6U;
constexpr std::uint32_t kMaxCodePoint = 0x10FFFFU;
constexpr std::uint32_t kSurrogateMin = 0xD800U;
constexpr std::uint32_t kSurrogateMax = 0xDFFFU;

constexpr std::string_view kBomUtf32Le{"\xFF\xFE\x00\x00", 4};
constexpr std::string_view kBomUtf32Be{"\x00\x00\xFE\xFF", 4};
constexpr std::string_view kBomUtf16Le{"\xFF\xFE", 2};
constexpr std::string_view kBomUtf16Be{"\xFE\xFF", 2};
constexpr std::string_view kBomUtf8{"\xEF\xBB\xBF", 3};

struct SequenceInfo {
  std::size_t extra;
  std::uint32_t payload;
  std::uint32_t minCodePoint;
};

auto DecodeLead(unsigned char lead) -> std::optional<SequenceInfo> {
  if (lead >= kUtf8TwoByteLeadMin && lead <= kUtf8TwoByteLeadMax) {
    return SequenceInfo{.extra = kUtf8TwoByteExtra,
                        .payload = lead & kUtf8TwoBytePayloadMask,
                        .minCodePoint = kUtf8TwoByteMinCodePoint};
  }
  if (lead >= kUtf8ThreeByteLeadMin && lead <= kUtf8ThreeByteLeadMax) {
    return SequenceInfo{.extra = kUtf8ThreeByteExtra,
                        .payload = lead & kUtf8ThreeBytePayloadMask,
                        .minCodePoint = kUtf8ThreeByteMinCodePoint};
  }
  if (lead >= kUtf8FourByteLeadMin && lead <= kUtf8FourByteLeadMax) {
    return SequenceInfo{.extra = kUtf8FourByteExtra,
                        .payload = lead & kUtf8FourBytePayloadMask,
                        .minCodePoint = kUtf8FourByteMinCodePoint};
  }
  return std::nullopt;
}

auto FindInvalidUtf8(std::string_view data) -> std::optional<std::size_t> {
  std::size_t i = 0;
  while (i < data.size()) {
    const auto lead = static_cast<unsigned char>(data.at(i));
    if (lead <= kAsciiMax) {
      ++i;
      continue;
    }

    const auto info = DecodeLead(lead);
    if (!info || info->extra >= data.size() - i) {
      return i;
    }

    std::uint32_t codePoint = info->payload;
    for (std::size_t k = 1; k <= info->extra; ++k) {
      const auto byte = static_cast<unsigned char>(data.at(i + k));
      if (byte < kContinuationMin || byte > kContinuationMax) {
        return i;
      }
      codePoint =
          (codePoint << kContinuationShift) | (byte & kContinuationPayloadMask);
    }

    if (codePoint < info->minCodePoint || codePoint > kMaxCodePoint ||
        (codePoint >= kSurrogateMin && codePoint <= kSurrogateMax)) {
      return i;
    }
    i += info->extra + 1;
  }
  return std::nullopt;
}

auto FindFirstBadByte(std::string_view data) -> std::optional<std::size_t> {
  const auto invalid = FindInvalidUtf8(data);
  const auto nul = data.find('\0');
  if (nul != std::string_view::npos && (!invalid || nul < *invalid)) {
    return nul;
  }
  return invalid;
}

auto EncodingName(Encoding encoding) -> const char* {
  switch (encoding) {
    case Encoding::kUtf8:
      return "UTF-8";
    case Encoding::kUtf16Le:
      return "UTF-16LE";
    case Encoding::kUtf16Be:
      return "UTF-16BE";
    case Encoding::kUtf32Le:
      return "UTF-32LE";
    case Encoding::kUtf32Be:
      return "UTF-32BE";
    case Encoding::kUnknown:
      return "UNKNOWN";
  }
  return "UNKNOWN";
}

auto DetectEncoding(std::string_view data) -> Encoding {
  if (data.starts_with(kBomUtf32Le)) {
    return Encoding::kUtf32Le;
  }
  if (data.starts_with(kBomUtf32Be)) {
    return Encoding::kUtf32Be;
  }
  if (data.starts_with(kBomUtf16Le)) {
    return Encoding::kUtf16Le;
  }
  if (data.starts_with(kBomUtf16Be)) {
    return Encoding::kUtf16Be;
  }
  if (data.starts_with(kBomUtf8)) {
    return FindFirstBadByte(data.substr(kBomUtf8.size())) ? Encoding::kUnknown
                                                          : Encoding::kUtf8;
  }
  return FindFirstBadByte(data) ? Encoding::kUnknown : Encoding::kUtf8;
}

void Report(SL::ErrorContainer& errors, SL::SymbolTable& symbols,
            SL::PathId fileId, const std::string& message) {
  const verihogg_lint::LintId ruleId{
      verihogg_lint::LINT_FILE_ENCODING_MUST_BE_SAME};
  const SL::Location location{fileId, 1U, 1U, symbols.registerSymbol(message)};
  SL::Error error(ruleId, location);
  errors.addError(error, false);
}

}  // namespace

void CheckFileEncodingMustBeSame(SL::Design* design, SL::ErrorContainer* errors,
                                 SL::SymbolTable* symbols) {
  if (design == nullptr || errors == nullptr || symbols == nullptr) {
    return;
  }

  SL::FileSystem* const fileSystem = SL::FileSystem::getInstance();

  std::map<std::string, SL::PathId> files;
  for (const auto& entry : design->getAllPPFileContents()) {
    const SL::FileContent* content = entry.second;
    if (content == nullptr) {
      continue;
    }

    const SL::PathId fileId = content->getFileId();
    if (!fileId) {
      continue;
    }

    std::string path(fileSystem->toPath(fileId));
    if (!path.empty()) {
      files.try_emplace(std::move(path), fileId);
    }
  }

  struct FileInfo {
    SL::PathId fileId{};
    std::string path;
    Encoding encoding = Encoding::kUnknown;
  };

  std::vector<FileInfo> fileInfos;
  fileInfos.reserve(files.size());
  std::vector<char> bytes;
  for (const auto& [path, fileId] : files) {
    bytes.clear();
    if (!fileSystem->loadContent(fileId, bytes) || bytes.empty()) {
      continue;
    }

    const std::string_view data(bytes.data(), bytes.size());
    fileInfos.push_back(FileInfo{
        .fileId = fileId, .path = path, .encoding = DetectEncoding(data)});
  }

  if (fileInfos.size() < 2) {
    return;
  }

  std::map<Encoding, std::size_t> counts;
  for (const FileInfo& file : fileInfos) {
    ++counts[file.encoding];
  }

  auto reference = fileInfos.front().encoding;
  std::size_t referenceCount = counts.at(reference);
  for (const FileInfo& file : fileInfos) {
    const std::size_t count = counts.at(file.encoding);
    if (count > referenceCount) {
      referenceCount = count;
      reference = file.encoding;
    }
  }

  for (const FileInfo& file : fileInfos) {
    if (file.encoding == reference) {
      continue;
    }

    const std::string message = file.path + " (found " +
                                EncodingName(file.encoding) + ", reference " +
                                EncodingName(reference) + ")";
    Report(*errors, *symbols, file.fileId, message);
  }
}
