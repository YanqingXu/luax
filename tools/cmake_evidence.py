"""读取现有源码策略扫描的 CMake 模块；目标/CTest 边界使用配置图。"""

from pathlib import Path


def read_cmake_evidence(root: Path) -> str:
    paths = [root / "CMakeLists.txt", *sorted((root / "cmake/tests").glob("*.cmake"))]
    return "\n".join(path.read_text(encoding="utf-8") for path in paths)
