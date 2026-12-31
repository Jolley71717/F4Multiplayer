#include "Test.h"

#include "SourceTree.h"

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

// The C# in tools is compiled when a tool runs, not by the build. tools/questscan.cs once reached a release without
// compiling: the tests that run it need the installed game, and the build machine has none. Compiling needs no game, only
// Windows PowerShell 5.1's own compiler, which is what the tools use.

#ifdef _WIN32
namespace
{
	// Compiles every .cs file under tools, and the C# written in the .ps1 files there (a here-string with a class in it;
	// rewardscan.ps1's goes on after questscan.cs). questfacts.cs uses questscan.cs's classes, so it is compiled together with
	// it, as the test that runs it does, and tools/oldgen's Match.cs with its Pe.cs, as run.ps1 does. Nothing is run or kept. A line "BAD <file>: <what>" for each error, a line "OK <file>"
	// for each that compiles.
	constexpr const char* COMPILE = R"PS(param([string]$Root)
$ErrorActionPreference = 'Stop'
$tools = Join-Path $Root 'tools'
$scan = [IO.File]::ReadAllText((Join-Path $tools 'questscan.cs'))
function Test-Source([string]$Name, [string[]]$Text) {
	$options = New-Object CodeDom.Compiler.CompilerParameters
	$options.GenerateInMemory = $true
	$options.ReferencedAssemblies.AddRange([string[]]@('System.dll', 'System.Core.dll', 'System.Drawing.dll', 'System.Windows.Forms.dll'))
	$found = (New-Object Microsoft.CSharp.CSharpCodeProvider).CompileAssemblyFromSource($options, $Text).Errors | Where-Object { -not $_.IsWarning }
	foreach ($e in $found) { "BAD ${Name}: line $($e.Line): $($e.ErrorNumber) $($e.ErrorText)" }
	if (-not $found) { "OK $Name" }
}
foreach ($file in Get-ChildItem $tools -Recurse -Filter *.cs) {
	$sources = @([IO.File]::ReadAllText($file.FullName))
	if ($file.Name -eq 'questfacts.cs') { $sources += $scan }
	if ($file.Name -eq 'Match.cs') { $sources += [IO.File]::ReadAllText((Join-Path $file.DirectoryName 'Pe.cs')) }
	Test-Source $file.Name $sources
}
foreach ($file in Get-ChildItem $tools -Recurse -Filter *.ps1) {
	$tokens = $null; $errors = $null
	$ast = [Management.Automation.Language.Parser]::ParseFile($file.FullName, [ref]$tokens, [ref]$errors)
	foreach ($e in $errors) { "BAD $($file.Name): line $($e.Extent.StartLineNumber): $($e.Message)" }
	$here = $ast.FindAll({ param($a) $a -is [Management.Automation.Language.StringConstantExpressionAst] -and $a.StringConstantType -eq 'SingleQuotedHereString' -and $a.Value -match '(?m)^\s*(public )?(static )?class \w' }, $true)
	foreach ($h in $here) {
		$before = if ($file.Name -eq 'rewardscan.ps1') { $scan + "`n" } else { '' }
		Test-Source $file.Name ($before + $h.Value)
	}
}
'DONE'
)PS";
}

TEST("tools: the C# the tools compile as they run does compile, and their scripts parse (Windows, no game needed)")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto script = Test::TempPath("toolsource", ".txt");
	const auto log = Test::TempPath("toolsource", ".log");
	std::ofstream{ script, std::ios::binary } << COMPILE;
	// Handed over as text, so it needs no script file to be allowed. PowerShell's single quotes are doubled in the paths, and
	// cmd takes the outermost quotes off.
	const auto quoted = [](const std::filesystem::path& a_path) {
		std::string out;
		for (const char c : a_path.string()) {
			out.append(c == '\'' ? 2 : 1, c);
		}
		return out;
	};
	const auto command = std::format("\"powershell -NoProfile -NonInteractive -Command \"& ([scriptblock]::Create([IO.File]::ReadAllText('{}'))) -Root '{}'\" > \"{}\" 2>&1\"", quoted(script), quoted(*root), log.string());
	const int  code = std::system(command.c_str());
	const auto said = SourceTree::Read(log);
	std::error_code ec;
	std::filesystem::remove(script, ec);
	std::filesystem::remove(log, ec);
	std::istringstream lines{ said };
	std::size_t        bad = 0;
	for (std::string line; std::getline(lines, line);) {
		if (line.starts_with("BAD ") && ++bad <= 10) {
			Test::Fail(__FILE__, __LINE__, line);
		}
	}
	// It ran to its end and looked at the ones known to be there.
	if (code != 0 || said.find("DONE") == std::string::npos) {
		Test::Fail(__FILE__, __LINE__, std::format("the check did not run (exit {}): {}", code, said.substr(0, 1000)));
	}
	for (const auto* name : { "questscan.cs", "audiolevel.cs", "setdefault.cs", "rewardscan.ps1", "fastlane.ps1", "input.ps1" }) {
		CHECK(said.find(std::string{ " " } + name) != std::string::npos);
	}
}
#endif
