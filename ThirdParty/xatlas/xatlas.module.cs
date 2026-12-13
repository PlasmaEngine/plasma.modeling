using PlasmaBuild.Core.Configuration;
using PlasmaBuild.Core.Rules;

// xatlas (MIT, https://github.com/jpcy/xatlas at f700c77): UV charting and packing for the modeling UV tools.
public class XatlasModule : ModuleRules
{
    public XatlasModule(BuildContext context) : base(context)
    {
        Type = ModuleType.ThirdParty;
        SourceDirectory = "ThirdParty/xatlas";

        // xatlas has no dllexport annotations; only ModelingPlugin calls it.
        ExportsSymbols = false;

        PublicIncludePaths.Add(".");

        // single-threaded, so charts and packing depend only on the input
        PrivateDefinitions.Add("XA_MULTITHREADED=0");
        PrivateDefinitions.Add("_CRT_SECURE_NO_WARNINGS");

        UseUnityBuild = false;
        TreatWarningsAsErrors = false;
    }
}
