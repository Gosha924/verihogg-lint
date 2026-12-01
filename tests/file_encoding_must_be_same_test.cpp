#include "rules/file_encoding_must_be_same.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "main/lint_rules.h"
#include "utils.h"

namespace fs = std::filesystem;

namespace {

constexpr auto kExpectedError =
    static_cast<SURELOG::ErrorDefinition::ErrorType>(
        verihogg_lint::LINT_FILE_ENCODING_MUST_BE_SAME);

auto BasePath() -> const fs::path {
  return fs::current_path() / ".." / ".." / "tests" / "FileChecks";
}

auto FixturePath(std::string_view relative_path) -> fs::path {
  return BasePath() / "FileEncodingMustBeSame" / relative_path;
}

auto NormalizePath(const fs::path& path) -> fs::path {
  std::error_code error_code;
  const fs::path canonical = fs::weakly_canonical(path, error_code);
  return error_code ? path.lexically_normal() : canonical;
}

auto PathsEqual(const std::string& actual, const fs::path& expected) -> bool {
  return NormalizePath(actual) == NormalizePath(expected);
}

auto HasSubstring(const std::string& text, std::string_view part) -> bool {
  return text.find(part) != std::string::npos;
}

auto RuleDiagnostics(const fs::path& file_path)
    -> std::vector<global::Diagnostic> {
  std::vector<global::Diagnostic> diagnostics =
      global::CollectDiagnostics(file_path, CheckFileEncodingMustBeSame);

  std::erase_if(diagnostics, [](const global::Diagnostic& diagnostic) {
    return diagnostic.type != kExpectedError;
  });
  return diagnostics;
}

}  // namespace

TEST(FileEncodingMustBeSame, NoError) {
  const fs::path tests_path{FixturePath("NoError")};

  global::CheckWithNoErrorsExpected(tests_path, CheckFileEncodingMustBeSame);
}

TEST(FileEncodingMustBeSame, UniformLatin1HasNoErrors) {
  const auto diagnostics =
      RuleDiagnostics(FixturePath("UniformLatin1/main.sv"));

  EXPECT_EQ(diagnostics.size(), 0U);
}

TEST(FileEncodingMustBeSame, Utf8BomHasNoErrors) {
  global::CheckWithNoErrorsExpected(FixturePath("Utf8Bom"),
                                    CheckFileEncodingMustBeSame);
}

TEST(FileEncodingMustBeSame, EmptyFilesDoNotAffectReference) {
  const auto diagnostics = RuleDiagnostics(FixturePath("EmptyFile/main.sv"));

  EXPECT_EQ(diagnostics.size(), 0U);
}

TEST(FileEncodingMustBeSame, CommentOnlyFileParticipatesInReference) {
  const auto diagnostics = RuleDiagnostics(FixturePath("CommentOnly/main.sv"));

  ASSERT_EQ(diagnostics.size(), 1U);
  const global::Diagnostic& diagnostic = diagnostics.front();
  EXPECT_TRUE(PathsEqual(diagnostic.path, FixturePath("CommentOnly/main.sv")));
  EXPECT_TRUE(HasSubstring(diagnostic.message,
                           "main.sv (found UNKNOWN, reference UTF-8)"));
}

TEST(FileEncodingMustBeSame, RaisesErrorForMismatchingFile) {
  const auto diagnostics = RuleDiagnostics(FixturePath("RaiseError/main.sv"));

  ASSERT_EQ(diagnostics.size(), 1U);
  const global::Diagnostic& diagnostic = diagnostics.front();
  EXPECT_EQ(diagnostic.type, kExpectedError);
  EXPECT_TRUE(
      PathsEqual(diagnostic.path, FixturePath("RaiseError/latin1.svh")));
  EXPECT_EQ(diagnostic.line, 1U);
  EXPECT_EQ(diagnostic.column, 1U);
  EXPECT_TRUE(HasSubstring(diagnostic.message,
                           "latin1.svh (found UNKNOWN, reference UTF-8)"));
}

TEST(FileEncodingMustBeSame, UsesLatin1AsReferenceWhenItIsTheMajority) {
  const auto diagnostics =
      RuleDiagnostics(FixturePath("Latin1Majority/main.sv"));

  ASSERT_EQ(diagnostics.size(), 1U);
  const global::Diagnostic& diagnostic = diagnostics.front();
  EXPECT_TRUE(
      PathsEqual(diagnostic.path, FixturePath("Latin1Majority/utf8.svh")));
  EXPECT_TRUE(HasSubstring(diagnostic.message,
                           "utf8.svh (found UTF-8, reference UNKNOWN)"));
}

TEST(FileEncodingMustBeSame, BreaksEncodingTieByLexicographicPath) {
  const auto diagnostics = RuleDiagnostics(FixturePath("Tie/z_main.sv"));

  ASSERT_EQ(diagnostics.size(), 1U);
  const global::Diagnostic& diagnostic = diagnostics.front();
  EXPECT_TRUE(PathsEqual(diagnostic.path, FixturePath("Tie/z_main.sv")));
  EXPECT_TRUE(HasSubstring(diagnostic.message,
                           "z_main.sv (found UNKNOWN, reference UTF-8)"));
}
