//
// Unified deterministic headless self-test suite, organized by subsystem domain
// (progression, combat, world, ui). Invoked via `--headless --self-test [--self-test-filter NAME]`.
//
#pragma once

#include <EASTL/string.h>

namespace Urho3D
{
class Context;
}

namespace Nr
{

/// Run deterministic headless self-tests. When filter is non-empty, only suites whose domain or
/// name contains filter (case-insensitive) are executed. Returns 0 on pass, non-zero on failure.
int RunSelfTests(Urho3D::Context* context, const ea::string& filter = {});

}
