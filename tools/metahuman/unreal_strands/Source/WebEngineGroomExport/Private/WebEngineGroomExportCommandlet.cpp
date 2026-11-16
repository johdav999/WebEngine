#include "WebEngineGroomExportCommandlet.h"
#include "Modules/ModuleManager.h"
#include "GroomAsset.h"
#include "HairDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Serialization/BufferArchive.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, WebEngineGroomExport)

UWebEngineGroomExportCommandlet::UWebEngineGroomExportCommandlet()
{
    IsClient = false; IsServer = false; IsEditor = true; LogToConsole = true;
}

int32 UWebEngineGroomExportCommandlet::Main(const FString& Params)
{
    FString AssetPath, Output, SourceContent;
    if (!FParse::Value(*Params, TEXT("Asset="), AssetPath) ||
        !FParse::Value(*Params, TEXT("Output="), Output) ||
        !FParse::Value(*Params, TEXT("SourceContent="), SourceContent))
    {
        UE_LOG(LogTemp, Error, TEXT("Required: -Asset=/Game/... -Output=absolute.uegroom -SourceContent=absolute/Content")); return 1;
    }
    FPaths::NormalizeDirectoryName(SourceContent); SourceContent += TEXT("/");
    FPaths::NormalizeFilename(Output);
    if (!AssetPath.StartsWith(TEXT("/Game/")) || FPaths::IsRelative(Output) || FPaths::IsRelative(SourceContent) ||
        Output.StartsWith(SourceContent, ESearchCase::IgnoreCase))
    { UE_LOG(LogTemp, Error, TEXT("Only /Game assets and absolute staging output outside source Content are supported")); return 1; }
    FPackageName::RegisterMountPoint(TEXT("/Game/"), SourceContent);
    UGroomAsset* Groom = LoadObject<UGroomAsset>(nullptr, *AssetPath);
    if (!Groom) { UE_LOG(LogTemp, Error, TEXT("Groom not found: %s"), *AssetPath); return 2; }
    const FHairDescription Hair = Groom->GetHairDescription();
    if (!Hair.IsValid() || Hair.GetNumStrands() > 262144 || Hair.GetNumVertices() > 8388608)
    { UE_LOG(LogTemp, Error, TEXT("Missing or over-budget source groom description")); return 3; }
    const auto Positions = Hair.VertexAttributes().GetAttributesRef<FVector3f>(HairAttribute::Vertex::Position);
    const auto Counts = Hair.StrandAttributes().GetAttributesRef<int32>(HairAttribute::Strand::VertexCount);
    const auto Guides = Hair.StrandAttributes().GetAttributesRef<int32>(HairAttribute::Strand::Guide);
    const auto RootUVs = Hair.StrandAttributes().GetAttributesRef<FVector2f>(HairAttribute::Strand::RootUV);
    const auto Groups = Hair.StrandAttributes().GetAttributesRef<int32>(HairAttribute::Strand::GroupID);
    const auto IDs = Hair.StrandAttributes().GetAttributesRef<int32>(HairAttribute::Strand::ID);
    const auto VertexWidths = Hair.VertexAttributes().GetAttributesRef<float>(HairAttribute::Vertex::Width);
    const auto StrandWidths = Hair.StrandAttributes().GetAttributesRef<float>(HairAttribute::Strand::Width);
    const auto GroomWidths = Hair.GroomAttributes().GetAttributesRef<float>(HairAttribute::Groom::Width);
    if (!Positions.IsValid() || !Counts.IsValid()) { UE_LOG(LogTemp, Error, TEXT("Missing source positions/counts")); return 3; }
    FBufferArchive Curves, Points;
    uint32 CurveCount=0, PointCount=0, SourceOffset=0, GuideCount=0;
    for (int32 I=0; I<Hair.GetNumStrands(); ++I)
    {
        const FStrandID ID(I); const int32 Count=Counts[ID];
        if (Count < 2 || Count > 4096 || uint64(SourceOffset)+Count > uint64(Hair.GetNumVertices()))
        { UE_LOG(LogTemp, Error, TEXT("Invalid source curve range")); return 3; }
        if (Guides.IsValid() && Guides[ID]!=0) { SourceOffset+=Count; ++GuideCount; continue; }
        uint32 First=PointCount, N=uint32(Count), Seed=IDs.IsValid()?uint32(IDs[ID]):uint32(I);
        int32 Group=Groups.IsValid()?Groups[ID]:0;
        FVector2f UV=RootUVs.IsValid()?RootUVs[ID]:FVector2f::ZeroVector;
        Curves << First << N << UV.X << UV.Y << Seed << Group;
        float Width=.01f; // Same centimetre diameter fallback as Epic GroomBuilder.
        if(GroomWidths.IsValid()) Width=GroomWidths[FGroomID(0)];
        if(StrandWidths.IsValid()) Width=StrandWidths[ID];
        for (int32 J=0; J<Count; ++J)
        {
            const FVertexID Vertex(SourceOffset+J); FVector3f P=Positions[Vertex];
            float W=VertexWidths.IsValid()?VertexWidths[Vertex]:Width;
            if(!FMath::IsFinite(P.X)||!FMath::IsFinite(P.Y)||!FMath::IsFinite(P.Z)||!FMath::IsFinite(W)||W<0||W>4)
            { UE_LOG(LogTemp, Error, TEXT("Nonfinite or over-budget source position/width")); return 3; }
            Points << P.X << P.Y << P.Z << W;
        }
        ++CurveCount; PointCount+=N; SourceOffset+=Count;
    }
    if(!CurveCount||!PointCount||SourceOffset!=uint32(Hair.GetNumVertices()))
    { UE_LOG(LogTemp, Error, TEXT("Empty or noncontiguous source groom")); return 3; }
    FBufferArchive Bytes;
    ANSICHAR Magic[8]={'W','E','U','G','0','0','0','1'}; Bytes.Serialize(Magic,8);
    Bytes << CurveCount << PointCount; Bytes.Append(Curves); Bytes.Append(Points);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output), true);
    const FString Temporary=Output+TEXT(".tmp");
    if(!FFileHelper::SaveArrayToFile(Bytes,*Temporary)||!IFileManager::Get().Move(*Output,*Temporary,true,true))
    { UE_LOG(LogTemp, Error, TEXT("Cannot publish staging file")); return 4; }
    auto Report=MakeShared<FJsonObject>();
    Report->SetStringField(TEXT("asset"),AssetPath); Report->SetStringField(TEXT("sourceContent"),SourceContent);
    Report->SetStringField(TEXT("coordinateSystem"),TEXT("Unreal local centimetres, Z up; diameter in centimetres"));
    Report->SetStringField(TEXT("source"),TEXT("UGroomAsset::GetHairDescription; render strands only, guides excluded"));
    Report->SetNumberField(TEXT("curves"),CurveCount); Report->SetNumberField(TEXT("points"),PointCount);
    Report->SetNumberField(TEXT("sourceCurves"),Hair.GetNumStrands()); Report->SetNumberField(TEXT("guidesExcluded"),GuideCount);
    Report->SetBoolField(TEXT("vertexWidths"),VertexWidths.IsValid()); Report->SetBoolField(TEXT("strandWidths"),StrandWidths.IsValid());
    Report->SetBoolField(TEXT("groomWidths"),GroomWidths.IsValid()); Report->SetBoolField(TEXT("rootUVs"),RootUVs.IsValid());
    FString JSON; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&JSON));
    FFileHelper::SaveStringToFile(JSON,*(Output+TEXT(".json")));
    UE_LOG(LogTemp, Display, TEXT("WEBENGINE_GROOM_EXPORTED %s curves=%u points=%u"),*Output,CurveCount,PointCount);
    return 0;
}
