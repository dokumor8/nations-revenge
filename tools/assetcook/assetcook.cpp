//
// assetcook - cook Blender's .glb output into rbfx resources.
//
// The pipeline is: tools/blender/generate_assets.py writes Data/Source/*.glb, and this tool
// turns every one of them into a Data/Models/*.mdl plus the material .xml files that the model
// references. rbfx has no FBX/OBJ importer, and its glTF importer is a library class with no
// command line front end outside the editor, so this is the only place that knows about the
// engine's resource formats.
//
// WHY a hand rolled Context instead of Urho3D::Engine: the engine's entry point always creates
// subsystems this tool has no use for (a window, input, audio, the UI). The importer itself never
// touches a graphics device - gpuResources_ stays off, so textures are written out as files
// instead of being uploaded - but it does build a scene and components for the prefab it emits,
// which means the object factories of the graphics and scene libraries have to exist. Registering
// exactly those libraries is what keeps the tool runnable on a headless build machine.
//

// Every container and string type this tool names needs its own header: the tool is not part of
// the Urho3D target, so it never sees the engine's precompiled header that would otherwise pull
// them in transitively.
#include <EASTL/sort.h>
#include <EASTL/string.h>
#include <EASTL/unordered_map.h>
#include <EASTL/utility.h>
#include <EASTL/vector.h>

#include <Urho3D/Container/Ptr.h>
#include <Urho3D/Container/Str.h>
#include <Urho3D/Core/Context.h>
#include <Urho3D/Core/ProcessUtils.h>
#include <Urho3D/Core/StringUtils.h>
#include <Urho3D/Core/Timer.h>
#include <Urho3D/Core/WorkQueue.h>
#include <Urho3D/Graphics/Graphics.h>
#include <Urho3D/IO/FileSystem.h>
#include <Urho3D/IO/Log.h>
#include <Urho3D/IO/VirtualFileSystem.h>
#include <Urho3D/RenderPipeline/RenderPath.h>
#include <Urho3D/RenderPipeline/RenderPipeline.h>
#include <Urho3D/Resource/ResourceCache.h>
#include <Urho3D/Scene/Scene.h>
#include <Urho3D/Utility/GLTFImporter.h>

#include <exception>

using namespace Urho3D;

namespace
{

/// Exit codes. Anything non-zero means "the caller should stop the build".
constexpr int ExitCodeOk = 0;
constexpr int ExitCodeUsage = 1;
constexpr int ExitCodeBadPath = 2;
constexpr int ExitCodeImportFailed = 3;
constexpr int ExitCodeSaveFailed = 4;

void PrintUsage()
{
    URHO3D_LOGINFO("assetcook - convert a .glb into rbfx resources (.mdl and material .xml)\n"
                   "\n"
                   "Usage:\n"
                   "  assetcook <input.glb> <outputDir> [--name <resourceName>] [--coredata <dir>] "
                   "[--no-prefab]\n"
                   "\n"
                   "  input.glb        A .glb produced by tools/blender/generate_assets.py.\n"
                   "  outputDir        Resource root to cook into. Files are written to\n"
                   "                   <outputDir>/Models/<mesh>.mdl and\n"
                   "                   <outputDir>/Materials/<material>.xml, so passing 'Data'\n"
                   "                   puts the models in Data/Models next to the level data.\n"
                   "  --name           Asset name (the root node of the cooked prefab). Defaults to\n"
                   "                   the input file name.\n"
                   "  --coredata       Directory holding the engine's CoreData (techniques). Found\n"
                   "                   automatically next to the executable when omitted.\n"
                   "  --no-prefab      Delete the .prefab the importer writes. Useful when several\n"
                   "                   assets are cooked into one directory, because they would all\n"
                   "                   be called Prefab.prefab.");
}

/// Everything the command line can say.
struct Options
{
    ea::string inputFile_;
    ea::string outputDir_;
    ea::string assetName_;
    ea::string coreDataDir_;
    bool removePrefabs_{false};
};

/// Parse the arguments, or return false and fill 'error' with something the user can act on.
bool ParseCommandLine(const ea::vector<ea::string>& arguments, Options& options, ea::string& error)
{
    ea::vector<ea::string> positional;
    for (unsigned i = 0; i < arguments.size(); ++i)
    {
        const ea::string& argument = arguments[i];

        if (argument == "--help" || argument == "-h")
        {
            error.clear();
            return false;
        }
        else if (argument == "--no-prefab")
        {
            options.removePrefabs_ = true;
        }
        else if (argument == "--name" || argument == "--coredata")
        {
            if (i + 1 >= arguments.size())
            {
                error = Format("'{}' needs a value", argument);
                return false;
            }
            const ea::string& value = arguments[++i];
            if (argument == "--name")
                options.assetName_ = value;
            else
                options.coreDataDir_ = value;
        }
        else if (argument.starts_with("--"))
        {
            error = Format("unknown option '{}'", argument);
            return false;
        }
        else
        {
            positional.push_back(argument);
        }
    }

    if (positional.size() != 2)
    {
        if (positional.empty())
            error = "no input file given";
        else
            error = Format("expected an input file and an output directory, got {} arguments", positional.size());
        return false;
    }

    options.inputFile_ = positional[0];
    options.outputDir_ = positional[1];
    return true;
}

/// Look for the CoreData directory that holds the techniques the importer needs.
/// The materials it writes reference "Techniques/LitOpaque.xml" and friends, and the importer
/// throws when a technique cannot be resolved, so a missing CoreData is a hard failure.
ea::string FindCoreDataDir(FileSystem* fileSystem)
{
    StringVector candidates;
    // Next to the executable first: CMake copies CoreData into the build output directory.
    candidates.push_back(AddTrailingSlash(fileSystem->GetProgramDir()) + "CoreData");
    candidates.push_back(AddTrailingSlash(fileSystem->GetProgramDir()) + "../bin/CoreData");
#ifdef NR_PROJECT_ROOT
    candidates.push_back(ea::string(NR_PROJECT_ROOT) + "/build/bin/CoreData");
    candidates.push_back(ea::string(NR_PROJECT_ROOT) + "/../../rbfx/bin/CoreData");
#endif

    for (const ea::string& candidate : candidates)
    {
        if (fileSystem->DirExists(candidate))
            return AddTrailingSlash(candidate);
    }
    return EMPTY_STRING;
}

/// Register the object factories the importer relies on, and nothing else.
void RegisterImportLibraries(Context& context)
{
    // Materials, models, textures, lights and the drawable components used by the cooked prefab.
    RegisterGraphicsLibrary(&context);
    // Nodes, scenes and the prefab resource itself.
    RegisterSceneLibrary(&context);
    // The scene importer always adds these two components to the scenes it cooks.
    RenderPipeline::RegisterObject(&context);
    RenderPath::RegisterObject(&context);
}

/// Cook one file. Returns an exit code.
int Cook(const Options& options)
{
    Context context;
    // The subsystems Engine::Engine() registers before it can decide about a window, in the same
    // order: everything the import path can reach, and nothing that needs a device.
    context.RegisterSubsystem(new Time(&context));
    context.RegisterSubsystem(new WorkQueue(&context));
    context.RegisterSubsystem(new FileSystem(&context));
    context.RegisterSubsystem(new VirtualFileSystem(&context));
#if URHO3D_LOGGING
    context.RegisterSubsystem(new Log(&context));
#endif
    context.RegisterSubsystem(new ResourceCache(&context));
    RegisterImportLibraries(context);

    auto* fileSystem = context.GetSubsystem<FileSystem>();
    auto* virtualFileSystem = context.GetSubsystem<VirtualFileSystem>();

    // Mount the writable file system and the engine's core data. MountRoot is what makes absolute
    // output paths resolvable - a relative path would be read as a URI scheme by FileIdentifier.
    virtualFileSystem->MountAliasRoot();
    virtualFileSystem->MountRoot();

    const ea::string currentDir = AddTrailingSlash(fileSystem->GetCurrentDir());
    const ea::string coreDataDir = options.coreDataDir_.empty() ? FindCoreDataDir(fileSystem) : options.coreDataDir_;
    if (coreDataDir.empty() || !fileSystem->DirExists(coreDataDir))
    {
        URHO3D_LOGERROR("Cannot find the engine's CoreData directory. Pass it with --coredata.");
        return ExitCodeBadPath;
    }
    URHO3D_LOGINFO("Using core data from '{}'", coreDataDir);
    virtualFileSystem->MountDir(coreDataDir);

    const ea::string inputFile = GetAbsolutePath(options.inputFile_, currentDir);
    if (!fileSystem->FileExists(inputFile))
    {
        URHO3D_LOGERROR("Input file '{}' does not exist", inputFile);
        return ExitCodeBadPath;
    }
    if (!fileSystem->CreateDirsRecursive(options.outputDir_))
    {
        URHO3D_LOGERROR("Cannot create output directory '{}'", options.outputDir_);
        return ExitCodeBadPath;
    }
    const ea::string outputPath = GetAbsolutePath(options.outputDir_, currentDir, true);

    GLTFImporterSettings settings;
    settings.assetName_ = options.assetName_.empty() ? GetFileName(inputFile) : options.assetName_;
    settings.scale_ = 1.0f;
    // Leave the handedness to the importer: with mirrorX_ off it flips the whole scene from
    // glTF's right handed space to the engine's left handed one, which leaves +Y up and +Z
    // forward untouched. tools/blender/verify_assets.py checks the .glb side of that contract.
    settings.mirrorX_ = false;
    // No graphics device, so texture resources are held as files rather than GPU objects.
    settings.gpuResources_ = false;
    settings.cleanupRootNodes_ = true;
    // Skip the preview only content. It is meant for the editor viewport, and the probe in
    // particular would drag a cubemap through a texture cache that has no device behind it.
    settings.preview_.addSkybox_ = false;
    settings.preview_.addReflectionProbe_ = false;

    // The importer registers what it produces as manual resources in the cache and releases them
    // in its destructor, so it has to be gone before the cache it borrowed from.
    {
        const SharedPtr<GLTFImporter> importer = MakeShared<GLTFImporter>(&context, settings);

        if (!importer->LoadFile(inputFile))
        {
            URHO3D_LOGERROR("Failed to read '{}' as glTF. Is it a valid .glb?", inputFile);
            return ExitCodeImportFailed;
        }

        // An empty resource name prefix keeps the resource names identical to their paths
        // relative to the output directory: Models/crate.mdl, Materials/crate_body.xml, ...
        if (!importer->Process(outputPath, EMPTY_STRING, nullptr))
        {
            URHO3D_LOGERROR("Failed to convert '{}'", inputFile);
            return ExitCodeImportFailed;
        }

        if (!importer->SaveResources())
        {
            URHO3D_LOGERROR("Failed to write the cooked resources into '{}'", outputPath);
            return ExitCodeSaveFailed;
        }

        ea::vector<ea::pair<ea::string, ea::string>> resources;
        for (const auto& [resourceName, fileName] : importer->GetSavedResources())
        {
            if (options.removePrefabs_ && fileName.ends_with(".prefab"))
            {
                // Several assets cooked into one directory would all want to be Prefab.prefab.
                fileSystem->Delete(fileName);
                continue;
            }
            resources.emplace_back(resourceName, fileName);
        }
        ea::sort(resources.begin(), resources.end(),
            [](const ea::pair<ea::string, ea::string>& lhs, const ea::pair<ea::string, ea::string>& rhs)
            { return lhs.first < rhs.first; });

        URHO3D_LOGINFO("Cooked '{}' into '{}':", inputFile, outputPath);
        for (const auto& [resourceName, fileName] : resources)
            URHO3D_LOGINFO("  {}  ->  {}", resourceName, fileName);
        URHO3D_LOGINFO("{} resource(s) written", resources.size());

        if (resources.empty())
        {
            // An empty .glb imports "successfully" but produces nothing usable.
            URHO3D_LOGERROR("'{}' produced no resources", inputFile);
            return ExitCodeImportFailed;
        }
    }

    return ExitCodeOk;
}

} // namespace

int main(int argc, char** argv)
{
    // ParseArguments drops the executable name, so arguments[0] is the input file.
    const ea::vector<ea::string> arguments = ParseArguments(argc, argv);

    Options options;
    ea::string error;
    if (!ParseCommandLine(arguments, options, error))
    {
        if (!error.empty())
            URHO3D_LOGERROR("{}", error);
        PrintUsage();
        return error.empty() ? ExitCodeOk : ExitCodeUsage;
    }

    // A malformed file makes the importer throw from deep inside tinygltf, and nothing in this
    // tool is worth crashing over: report it and let the build fail with a readable message.
    try
    {
        return Cook(options);
    }
    catch (const std::exception& e)
    {
        URHO3D_LOGERROR("Unhandled exception while cooking '{}': {}", options.inputFile_, e.what());
        return ExitCodeImportFailed;
    }
    catch (...)
    {
        URHO3D_LOGERROR("Unhandled exception while cooking '{}'", options.inputFile_);
        return ExitCodeImportFailed;
    }
}
