#include "RendererAssets/ShaderAnalyzer.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>

namespace fs = std::filesystem;
using namespace rendering::assets;

int failures = 0;

void Check(bool ok, const std::string& label)
{
    std::cout << (ok ? "PASS " : "FAIL ") << label << '\n';
    if (!ok) ++failures;
}

std::string Read(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    file.exceptions(std::ios::badbit);
    if (!file) throw std::runtime_error(path.string());
    return {std::istreambuf_iterator<char>(file), {}};
}

ShaderAnalysisResult Run(const fs::path& path, const std::string& input, bool success = true)
{
    std::cout << "\n--- " << path << " ---\n" << input << std::endl;
    auto data = AnalyzeShaderSource({path, input});
    std::cout << "succeeded=" << data.result.succeeded << " message=[" << data.result.message
              << "] failureKind=" << static_cast<int>(data.result.failureKind)
              << "\ndiagnostics=[" << data.diagnostics << "]\n";
    Check(data.result.succeeded == success, "status");
    std::cout << "includes=" << data.includes.size() << '\n';
    for (const auto& include : data.includes)
        std::cout << include.logicalPath << " text=[" << include.text << "]\n";
    std::cout << "variables=" << data.variables.size() << '\n';
    for (const auto& v : data.variables)
        std::cout << v.name << " type=[" << v.type << "] defaultValue=[" << v.defaultValue
                  << "] sourcePath=" << v.sourcePath << " sourceOffset=" << v.sourceOffset << '\n';
    std::cout << "macros=" << data.macros.size() << '\n';
    for (const auto& m : data.macros)
        std::cout << m.name << " sourcePath=" << m.sourcePath << " sourceOffset=" << m.sourceOffset << '\n';
    return data;
}

void Variable(const ShaderAnalysisResult& data, const fs::path& path,
              std::string name, std::string type)
{
    auto found = std::find_if(data.variables.begin(), data.variables.end(),
        [&](const auto& v) { return v.name == name && v.sourcePath == path; });
    Check(found != data.variables.end(), name + " declaration and path");
    if (found == data.variables.end()) return;
    Check(found->type == type || found->type == "const " + type, name + " type " + type);
    const auto text = Read(path);
    Check(found->sourceOffset == text.find(name), name + " byte offset");
}

template<class Analysis>
void TestMaterialTags(const fs::path& mainPath, const fs::path& dir)
{
    if constexpr (requires(Analysis data) { data.variables.front().materialArguments; })
    {
        const std::string tags = R"(#define MATERIAL_PARAMETER(...)
    cbuffer MaterialParameters : register(b5, space0) {
        MATERIAL_PARAMETER(Color)
        float4 Tint = float4(1, 0, 0, 1);
        MATERIAL_PARAMETER(Range(0.0, 1.0)) /* gap */ float Roughness = 0.4f;
        float InternalValue;
    };
    MATERIAL_PARAMETER() Texture2D BaseColor : register(t0);
    #if 0
    MATERIAL_PARAMETER() Texture2D Hidden;
    #endif
    )";
        Analysis tagged = Run(mainPath, tags);
        Check(tagged.variables.size() == 4 && tagged.macros.size() == 3, "active declarations and tags");
        if (tagged.macros.size() == 3)
        {
            Check(tagged.macros[1].arguments == "Range(0.0, 1.0)" && tagged.macros[1].endOffset == tags.find(" /* gap */"),
                  "macro arguments and exclusive end");
        }

        for (const auto& variable : tagged.variables)
        {
            std::cout << variable.name << " tag=" << variable.materialArguments.value_or("<none>") << '\n';
        }

        if (tagged.variables.size() == 4)
        {
            const auto& vars = tagged.variables;
            Check(vars[0].materialArguments == "Color" && vars[0].defaultValue == "float4(1, 0, 0, 1)", "color expression");
            Check(vars[1].materialArguments == "Range(0.0, 1.0)" && vars[1].defaultValue == "0.4f", "range expression");
            Check(!vars[2].materialArguments, "untagged member");
            Check(vars[3].materialArguments == "" && vars[3].defaultValue.empty(), "empty texture tag");
        }

        const std::string marker = "#define MATERIAL_PARAMETER(...)\n";
        const auto taggedInclude = dir / "Tagged.hlsli";
        std::ofstream(taggedInclude, std::ios::binary)
            << "cbuffer Included : register(b5) {\r\nMATERIAL_PARAMETER() float Amount = -0.25f;\r\n};\r\n";
        Analysis included = Run(mainPath, marker + "#include \"Tagged.hlsli\"\n");
        Check(included.variables.size() == 1 && included.variables.front().sourcePath == taggedInclude &&
              included.variables.front().materialArguments == "" && included.variables.front().defaultValue == "-0.25f",
              "included b5, implicit space0, signed initializer");

        for (const auto& invalid : {
            "float F() { MATERIAL_PARAMETER() float Local = 1; return Local; }",
            "struct S { MATERIAL_PARAMETER() float Field; };",
            "cbuffer Other : register(b5, space1) { MATERIAL_PARAMETER() float X; };",
            "cbuffer Other : register(b0) { MATERIAL_PARAMETER() float X; };",
            "MATERIAL_PARAMETER() Texture2D Wrong : register(t0, space1);",
            "MATERIAL_PARAMETER() SamplerState S;",
            "MATERIAL_PARAMETER() float Global;",
            "MATERIAL_PARAMETER()"})
        {
            auto rejected = Run(mainPath, marker + invalid, false);
            Check(rejected.diagnostics.find("invalid MATERIAL_PARAMETER target") != std::string::npos,
                  "invalid tag diagnostic");
        }

        const std::string buffer = marker + "cbuffer Settings : register(b5, space0) {\n";

        for (const auto& type : {"float", "float2", "float3", "float4", "int", "int2", "int3", "int4",
                                 "uint", "uint2", "uint3", "uint4", "bool", "float4x4", "row_major float4x4",
                                 "column_major float4x4"})
        {
            Analysis accepted = Run(mainPath, buffer + "MATERIAL_PARAMETER() " + type + " Value; };");
            Check(accepted.variables.size() == 1 && accepted.variables.front().materialArguments.has_value(),
                  std::string("supported type ") + type);
        }

        for (const auto& declaration : {"bool2 Value", "float3x3 Value", "float2x4 Value", "float Value[3]",
                                        "Custom Value", "double Value", "int4x4 Value"})
        {
            const std::string prefix = marker + "struct Custom { float Field; };\ncbuffer Settings : register(b5) { ";
            Analysis denied = Run(mainPath, prefix + "MATERIAL_PARAMETER() " + declaration + "; };", false);
            Check(denied.diagnostics.find("invalid MATERIAL_PARAMETER target") != std::string::npos,
                  std::string("unsupported type ") + declaration);
        }

        auto rejectTag = [&](const std::string& text, const std::string& reason)
        {
            Analysis rejected = Run(mainPath, text, false);
            const auto offset = text.rfind("MATERIAL_PARAMETER");
            const auto expected = "@" + std::to_string(offset) + ": " + reason;
            Check(rejected.diagnostics.find(expected) != std::string::npos, expected);
            Check(std::none_of(rejected.variables.begin(), rejected.variables.end(),
                [](const auto& v) { return v.materialArguments.has_value(); }), "no rejected parameters");
        };

        const std::string multiple = "multiple declarators in MATERIAL_PARAMETER";
        const std::string duplicate = "duplicate MATERIAL_PARAMETER";
        rejectTag(buffer + "MATERIAL_PARAMETER() float A, B; };", multiple);
        rejectTag(buffer + "MATERIAL_PARAMETER() float2 A = float2(1, 2) /* , */ , B; };", multiple);
        rejectTag(marker + "MATERIAL_PARAMETER() Texture2D A, B;", multiple);
        rejectTag(buffer + "MATERIAL_PARAMETER() MATERIAL_PARAMETER() float A; };", duplicate);
        rejectTag(buffer + "MATERIAL_PARAMETER(Color) /* gap */\n MATERIAL_PARAMETER() float4 A; };", duplicate);
        rejectTag(marker + "MATERIAL_PARAMETER() MATERIAL_PARAMETER() Texture2D Tex;", duplicate);
        rejectTag(buffer + "MATERIAL_PARAMETER() // next\r\n MATERIAL_PARAMETER() MATERIAL_PARAMETER() float A; };", duplicate);
        rejectTag(buffer + "MATERIAL_PARAMETER() float A /* ; */ , B = 2; };", multiple);
        Analysis texture = Run(mainPath, marker + "MATERIAL_PARAMETER() Texture2D<float4> Map : register(t2, space0);");
        Check(texture.variables.size() == 1 && texture.variables.front().materialArguments.has_value(),
              "typed Texture2D in space0");

        Analysis separate = Run(mainPath, buffer +
            "float A, B; MATERIAL_PARAMETER() float2 Pair = float2(1, 2) /* , */; "
            "MATERIAL_PARAMETER() bool Enabled; };");
        Check(std::count_if(separate.variables.begin(), separate.variables.end(),
              [](const auto& v) { return v.materialArguments.has_value(); }) == 2,
              "untagged group and two independent tags");

    }
    else
    {
        std::cout << "SKIP material tags (requires ShaderAnalyzer candidate)\n";
    }
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const auto root = fs::absolute(argv[1]).lexically_normal();
    const auto dir = root / "build/ShaderAnalyzerInputs";
    fs::create_directories(dir);
    const auto mainPath = dir / "Test.hlsl";
    const std::string basicText =
        "// 日本語\r\nfloat Roughness = 0.5f;\r\nfloat Weight;\nfloat4 Tint = float4(1,0,0,1);\n"
        "Texture2D BaseTexture : register(t0);\nSamplerState LinearWrap : register(s0);\n";
    std::ofstream(mainPath, std::ios::binary) << basicText;
    auto basic = Run(mainPath, basicText);
    Check(basic.variables.size() == 5, "five declarations");
    Variable(basic, mainPath, "Roughness", "float");
    Variable(basic, mainPath, "Weight", "float");
    Variable(basic, mainPath, "Tint", "float4");
    Variable(basic, mainPath, "BaseTexture", "Texture2D");
    Variable(basic, mainPath, "LinearWrap", "SamplerState");

    Run(mainPath, "float Global; cbuffer Params { float Scale; };\n"
        "struct Data { float Value; }; float F(float arg) { float Value = arg; return Value; }\n");
    const std::string macroText = "#define FACTOR 2\r\n#define UNUSED 3\r\n// 日本語\r\nfloat A = FACTOR;\r\nfloat B = FACTOR;\n";
    auto macros = Run(mainPath, macroText);
    for (auto offset : {macroText.find("FACTOR;"), macroText.rfind("FACTOR;")})
        Check(std::count_if(macros.macros.begin(), macros.macros.end(),
            [&](const auto& m) { return m.sourceOffset == offset; }) == 1, "FACTOR byte offset " + std::to_string(offset));
    Check(macros.macros.size() == 2 && std::all_of(macros.macros.begin(), macros.macros.end(),
        [&](const auto& m) { return m.name == "FACTOR" && m.sourcePath == mainPath; }), "two FACTOR expansions");

    const auto leaf = dir / "Leaf.hlsli";
    const auto parent = dir / "Parent.hlsli";
    std::ofstream(leaf) << "#ifndef LEAF_H\n#define LEAF_H\nfloat LeafValue;\n#endif\n";
    std::ofstream(parent) << "#include \"Leaf.hlsli\"\nfloat ParentValue;\n";
    auto nested = Run(mainPath, "#include \"Parent.hlsli\"\n#include \"Leaf.hlsli\"\n");
    Check(nested.includes.size() == 2, "two unique includes");
    for (const auto& path : {leaf, parent})
        Check(std::count(nested.includes.begin(), nested.includes.end(),
            rendering::ShaderSource{path, Read(path)}) == 1, path.filename().string() + " path and bytes");
    Variable(nested, leaf, "LeafValue", "float");
    Variable(nested, parent, "ParentValue", "float");

    Check(!Run({}, "", false).result.message.empty(), "invalid path message");
    for (auto input : {"float Broken = ;", "#include \"MissingFile.hlsli\""})
    {
        auto error = Run(mainPath, input, false);
        Check(error.diagnostics.find("Test.hlsl") != std::string::npos &&
              error.diagnostics.find("error") != std::string::npos, "diagnostic location and severity");
        Check(error.variables.empty() && error.includes.empty() && error.macros.empty(), "empty on error");
    }

    const auto material = dir / "DefaultMaterial.hlsl";
    fs::copy_file(root / "Renderer/shaders/Common.hlsli", dir / "Common.hlsli", fs::copy_options::overwrite_existing);
    fs::copy_file(root / "FrameWork/shaders/MeshVariants/MeshMaterialInterface.hlsli",
                  dir / "MeshMaterialInterface.hlsli", fs::copy_options::overwrite_existing);
    fs::copy_file(root / "Editor/Modules/MaterialEditor/assets/DefaultMaterial.hlsl", material,
                  fs::copy_options::overwrite_existing);
    auto actual = Run(material, Read(material));
    Variable(actual, material, "BaseTexture", "Texture2D");
    Variable(actual, material, "LinearWrap", "SamplerState");
    TestMaterialTags<ShaderAnalysisResult>(mainPath, dir);
    std::cout << "Failures: " << failures << std::endl;
    return failures ? 1 : 0;
}

