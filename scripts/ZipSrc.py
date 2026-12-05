import os
from pathlib import Path
import zipfile


ROOT = Path(__file__).resolve().parent.parent
OUTPUT_DIR = ROOT / "private" / "Zipped"
OUTPUT_FILE = OUTPUT_DIR / "NeoWPF_Source.zip"
BUILD_OUTPUT_DIRECTORY_NAMES = frozenset(
    {
        ".cache",
        ".git",
        ".gradle",
        ".idea",
        ".mypy_cache",
        ".pytest_cache",
        ".ruff_cache",
        ".svn",
        ".vs",
        "__pycache__",
        "artifacts",
        "bin",
        "build",
        "builds",
        "cmakefiles",
        "coverage",
        "debug",
        "dist",
        "nlintbuild",
        "minsizerel",
        "node_modules",
        "obj",
        "out",
        "packages",
        "release",
        "relwithdebinfo",
        "target",
        "testing",
        "temporary",
        "vcpkg_installed",
        "x64",
        "nwpbuild",
    }
)

SOURCE_DIRECTORIES = (
    ROOT / "src",
    ROOT / "include",
    ROOT / "tests",
    ROOT / "private",
    ROOT / "docs",
    ROOT / "cmake",
    ROOT / "scripts",
    ROOT / "triplets",
    ROOT / "NeoCM" / "src",
    ROOT / "NeoCM" / "include",
    ROOT / "NeoCM" / "tests",
    ROOT / "NeoCM" / "cmake",
    ROOT / "NeoCM" / "scripts",
    ROOT / "NeoPM" / "src",
    ROOT / "NeoPM" / "include",
    ROOT / "NeoPM" / "tests",
    ROOT / "NeoPM" / "private",
    ROOT / "NeoPM" / "cmake",
    ROOT / "NeoLint" / "src",
    ROOT / "NeoLint" / "include",
    ROOT / "NeoLint" / "tests",
    ROOT / "NeoLint" / "cmake",
    ROOT / "dotnet",
    ROOT / "android",
)

SOURCE_FILES = (
    ROOT / "CMakeLists.txt",
    ROOT / "CMakePresets.json",
    ROOT / "Compile.md",
    ROOT / "LICENSE",
    ROOT / "NeoWPFVersion.txt",
    ROOT / "README.md",
    ROOT / "sdk-releases.json",
    ROOT / "vcpkg.json",
    ROOT / "NeoCM" / "CMakeLists.txt",
    ROOT / "NeoCM" / "CMakePresets.json",
    ROOT / "NeoPM" / "Build.md",
    ROOT / "NeoPM" / "CMakeLists.txt",
    ROOT / "NeoPM" / "CMakePresets.json",
    ROOT / "NeoPM" / "vcpkg.json",
    ROOT / "NeoLint" / "CMakeLists.txt",
    ROOT / "NeoLint" / "CMakePresets.json",
    ROOT / "NeoLint" / "NeoLintVersion.txt",
    ROOT / "NeoLint" / "README.md",
    ROOT / "NeoLint" / "vcpkg.json",
)


def is_excluded(path: Path) -> bool:
    if path == OUTPUT_DIR or OUTPUT_DIR in path.parents:
        return True

    if any(
        part.casefold() in BUILD_OUTPUT_DIRECTORY_NAMES
        for part in path.relative_to(ROOT).parts
    ):
        return True

    return path.name in {
        ".DS_Store",
        "CMakeCache.txt",
        "CTestCostData.txt",
        "Thumbs.db",
        "compile_commands.json",
    } or path.suffix.casefold() in {".pyc", ".pyo"}


def iter_dir_entries(source_dir: Path):
    for current_dir, directories, files in os.walk(source_dir):
        current_path = Path(current_dir)
        directories[:] = sorted(
            name
            for name in directories
            if not is_excluded(current_path / name)
        )

        for name in directories:
            yield current_path / name

        for name in sorted(files):
            entry = current_path / name
            if not is_excluded(entry):
                yield entry


def add_directory_to_zip(archive: zipfile.ZipFile, source_dir: Path) -> None:
    entries = list(iter_dir_entries(source_dir))

    if not entries:
        archive.writestr(f"{source_dir.relative_to(ROOT).as_posix()}/", "")
        return

    for entry in entries:
        archive_name = entry.relative_to(ROOT).as_posix()
        if entry.is_dir():
            archive.writestr(f"{archive_name}/", "")
        elif entry.is_file():
            archive.write(entry, archive_name)


def main() -> None:
    for source_dir in SOURCE_DIRECTORIES:
        if not source_dir.is_dir():
            raise FileNotFoundError(f"Source dir not found: {source_dir}")
    for source_file in SOURCE_FILES:
        if not source_file.is_file():
            raise FileNotFoundError(f"Source file not found: {source_file}")

    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)

    with zipfile.ZipFile(
        OUTPUT_FILE,
        mode="w",
        compression=zipfile.ZIP_DEFLATED,
        compresslevel=9,
    ) as archive:
        for source_dir in SOURCE_DIRECTORIES:
            add_directory_to_zip(archive, source_dir)
        for source_file in SOURCE_FILES:
            if not is_excluded(source_file):
                archive.write(source_file, source_file.relative_to(ROOT).as_posix())

    print(f"Created source archive: {OUTPUT_FILE}")


if __name__ == "__main__":
    main()
