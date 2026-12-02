#include "scene_audit.hpp"
#include "engine/desktop.hpp"
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>

namespace {
using namespace engine;

constexpr std::size_t warmupFrames=8;

void numbers(std::ostream& output,const std::vector<double>& values) {
    output<<'[';
    for(std::size_t i=0;i<values.size();++i) {
        if(i) output<<',';
        output<<values[i];
    }
    output<<']';
}

std::vector<DesktopView> desktopViews(const scene_validation::SceneAudit& audit,std::size_t index) {
    std::vector<DesktopView> result;
    for(const auto& view:audit.selectView(index))
        result.push_back({view.camera->id(),view.clearColor,view.skyEnabled,view.fogEnabled,
                          view.target,view.refreshSurface});
    return result;
}

struct ViewSample {
    std::vector<double> intervalMs,stepMs;
    std::vector<std::string> performance;
};

ViewSample captureView(DesktopHost& host,const std::filesystem::path& screenshot,
                       std::size_t sampleCount,DesktopBackend backend) {
    ViewSample sample;
    const auto initial=host.diagnostics();
    auto lastFrame=initial.presentedFrames;
    auto lastPerformance=initial.performance;
    const auto start=host.nowSeconds(),deadline=start+35;
    std::size_t presented=0;
    double previousStart=0;
    bool captureRequested=false;
    while(host.nowSeconds()<deadline) {
        host.application().setSuspended(false);
        const auto frameStart=host.nowSeconds();
        if(!host.step()) throw std::runtime_error("Desktop validation window closed");
        const auto stepMs=(host.nowSeconds()-frameStart)*1000;
        const auto diagnostics=host.diagnostics();
        if(!diagnostics.error.empty()) throw std::runtime_error(diagnostics.error);
        if(diagnostics.backend!=backend) throw std::runtime_error("Unexpected desktop render backend");
        if(captureRequested && !host.capturePending()) {
            if(!host.captureError().empty()) throw std::runtime_error(host.captureError());
            return sample;
        }
        if(diagnostics.presentedFrames==lastFrame) continue;
        lastFrame=diagnostics.presentedFrames;
        ++presented;
        if(diagnostics.performance!="{}" && diagnostics.performance!=lastPerformance) {
            sample.performance.push_back(diagnostics.performance);
            lastPerformance=diagnostics.performance;
        }
        if(presented>warmupFrames && previousStart>0 && sample.stepMs.size()<sampleCount) {
            sample.intervalMs.push_back((frameStart-previousStart)*1000);
            sample.stepMs.push_back(stepMs);
        }
        previousStart=frameStart;
        // Dawn emits performance snapshots at 250 ms intervals.
        if(!captureRequested && sample.stepMs.size()==sampleCount && !sample.performance.empty() && frameStart-start>=.25) {
            host.captureFrame(screenshot);
            captureRequested=true;
        }
    }
    throw std::runtime_error("Desktop validation timed out waiting for presentation or framebuffer capture");
}

void writeView(std::ostream& report,const std::string& camera,const std::string& screenshot,const ViewSample& sample) {
    report<<"{\"cameraId\":";
    scene_validation::quoteJson(report,camera);
    report<<",\"capture\":";
    scene_validation::quoteJson(report,screenshot);
    report<<",\"intervalMs\":";
    numbers(report,sample.intervalMs);
    report<<",\"stepMs\":";
    numbers(report,sample.stepMs);
    report<<",\"performance\":[";
    for(std::size_t i=0;i<sample.performance.size();++i) {
        if(i) report<<',';
        report<<sample.performance[i];
    }
    report<<"]}";
}
}

int wmain(int argc,wchar_t** argv) try {
    if(argc!=8) throw std::invalid_argument("Expected backend, scene.wescene, evidence directory, report.json, samples, width, height");
    const std::wstring backendName=argv[1];
    DesktopSettings settings;
    settings.backend=backendName==L"dawn" ? DesktopBackend::Dawn : DesktopBackend::Direct3D12;
    if(backendName!=L"dawn" && backendName!=L"d3d12") throw std::invalid_argument("Unknown desktop backend");
    settings.hidden=true;
    settings.width=std::stoul(argv[6]);settings.height=std::stoul(argv[7]);
    settings.quality.resolution.maxPixelRatio=1;
    const auto sampleCount=std::stoul(argv[5]);
    if(sampleCount<4 || sampleCount>120 || settings.width<64 || settings.width>1920 ||
       settings.height<64 || settings.height>1080) throw std::invalid_argument("Invalid validation size or sample count");
    const std::filesystem::path evidence=argv[3],reportPath=argv[4];
    const auto loadStart=std::chrono::steady_clock::now();
    auto document=SceneArchive::loadFile(std::filesystem::path(argv[2]));
    const auto archiveLoadMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-loadStart).count();
    const scene_validation::SceneAudit audit(document);
    DesktopHost host(settings);
    const auto sceneId=host.application().loadScene(std::move(document.scene));
    host.setViews(sceneId,desktopViews(audit,0));
    host.application().start(sceneId);
    host.setPaused(true);
    host.setWaterTime(0);
    std::ofstream report(reportPath);
    report.exceptions(std::ios::badbit|std::ios::failbit);
    report.imbue(std::locale::classic());
    report<<std::setprecision(9)<<"{\"archiveLoadMs\":"<<archiveLoadMs<<",\"audit\":"<<audit.json()<<",\"views\":[";
    for(std::size_t index=0;index<audit.viewCount();++index) {
        if(index) host.setViews(sceneId,desktopViews(audit,index));
        const auto screenshot="view-"+std::to_string(index)+".ppm";
        const auto sample=captureView(host,std::filesystem::absolute(evidence/screenshot),sampleCount,settings.backend);
        if(index) report<<',';
        writeView(report,audit.cameraId(index),screenshot,sample);
    }
    report<<"]}\n";
    report.close();
    return 0;
} catch(const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
