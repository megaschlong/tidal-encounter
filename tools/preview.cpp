// SPDX-License-Identifier: MIT
#include <QGuiApplication>
#include <QQuickView>
#include <QQuickItem>
#include <QQmlEngine>
#include <QCommandLineParser>
#include <QTimer>
#include <QImage>
#include <QRectF>
#include <QElapsedTimer>
#include <QQuickGraphicsConfiguration>
#include <QSurfaceFormat>
#ifdef GALAXY_GPU_TIMING
#include <rhi/qrhi.h>
#endif
#include <QVariantMap>
#include <cstdio>
#include <vector>
#include <algorithm>

int main(int argc,char **argv) {
    // --frame-log draws as fast as it can: a virtual compositor may never ask for frames
    for(int i=1;i<argc;++i) if(QByteArray(argv[i])=="--frame-log") { QSurfaceFormat f=QSurfaceFormat::defaultFormat(); f.setSwapInterval(0); QSurfaceFormat::setDefaultFormat(f); }
    QGuiApplication app(argc,argv);
    QCoreApplication::setApplicationName("galaxy-preview");
    QCommandLineParser p; p.addHelpOption();
    p.addOptions({{"record","Save frames to an existing directory","directory"},{"qml","Galaxy.qml path","path"},{"grab","Save a frame and exit","path"},{"dust","Dust pulse strength","strength","1"},{"time","Fixed scene time in seconds (negative is live)","seconds","-1"},{"camera-orbit","Minutes per camera orbit (0 is fixed)","minutes","20"},{"speed","Simulation speed multiplier (0-4)","factor","1"},{"audio","How strongly the galaxies pulse to sound (0-2)","strength","1"},{"audio-test","With --time or --record: answer a made-up moving spectrum at this pace (120 is normal)","bpm","0"},{"audio-log","Print what the wallpaper hears, once a second"},{"focus","Frame one galaxy (0-17) from close up","index","-1"},{"focus-zoom","Magnification for --focus","factor","4"},{"canvas","Full picture rectangle in window pixels, for spanning tests","x,y,w,h"},{"record-step","Scene seconds between recorded frames","seconds","0.1"},{"record-frames","Number of frames to record","count","160"},{"windows","Fake windows for the window nebulae, frame geometry in window pixels; the last field is 1 for the active window","x,y,w,h,active;..."},{"nebula","Window nebula strength (0-2)","strength","1"},{"soft-discs","Share of stars drawn as soft discs (0-1)","share","0"},{"gas","Smooth gas haze (0-2)","amount","1"},{"stars","Star count multiplier (0.25-10)","factor","1"},{"bright","Share of bright stars (0-0.5)","share","0.04"},{"frame-log","Print frames drawn and GPU time per frame, once a second"},{"bench","Render this many frames synchronously (each read back, so GPU time counts) and print the median time per frame","count"},{"size","Window dimensions","WxH","1280x720"},{"after","Capture delay in seconds","seconds","2"},{"quit-after","Exit after seconds","seconds","0"}});
    p.process(app);
    if(!p.isSet("qml")) p.showHelp(2);
    QQuickView view; view.setResizeMode(QQuickView::SizeRootObjectToView);
    if(p.isSet("frame-log")) { QQuickGraphicsConfiguration cfg=view.graphicsConfiguration(); cfg.setTimestamps(true); view.setGraphicsConfiguration(cfg); }
    // The simulation plugin ships inside the package (contents/ui/sim), imported by relative path.
    view.setTitle("Tidal Encounter — preview"); view.setColor(Qt::black);
    const auto wh=p.value("size").split('x');
    if(wh.size()!=2 || wh[0].toInt()<1 || wh[1].toInt()<1) return 2;
    view.resize(wh[0].toInt(),wh[1].toInt());
    view.setSource(QUrl::fromLocalFile(p.value("qml")));
    if(view.status()==QQuickView::Error) return 1;
    view.rootObject()->setProperty("cameraOrbitMinutes",p.value("camera-orbit").toDouble());
    view.rootObject()->setProperty("speed",p.value("speed").toDouble());
    view.rootObject()->setProperty("audioReaction",p.value("audio").toDouble());
    view.rootObject()->setProperty("audioTestBpm",p.value("audio-test").toDouble());
    view.rootObject()->setProperty("focusZoom",p.value("focus-zoom").toDouble());
    view.rootObject()->setProperty("focusGalaxy",p.value("focus").toInt());
    if(p.isSet("canvas")) {
        const auto c=p.value("canvas").split(',');
        if(c.size()!=4) return 2;
        view.rootObject()->setProperty("canvas",QRectF(c[0].toDouble(),c[1].toDouble(),c[2].toDouble(),c[3].toDouble()));
    }
    if(p.isSet("windows")) {
        QVariantList list;
        const auto rects=p.value("windows").split(';',Qt::SkipEmptyParts);
        for(int i=0;i<rects.size();++i) {
            const auto f=rects[i].split(',');
            if(f.size()<4) return 2;
            QVariantMap w;
            w["x"]=f[0].toDouble(); w["y"]=f[1].toDouble(); w["width"]=f[2].toDouble(); w["height"]=f[3].toDouble();
            w["active"]=f.size()>4 && f[4].trimmed()=="1";
            w["stack"]=w["active"].toBool()?1000+i:i; // the active window is in front
            w["id"]=QString("preview-%1").arg(i);
            list.append(w);
        }
        view.rootObject()->setProperty("windows",list);
        view.rootObject()->setProperty("windowNebula",p.value("nebula").toDouble());
    }
    view.rootObject()->setProperty("softDiscStars",p.value("soft-discs").toDouble());
    view.rootObject()->setProperty("gasGlow",p.value("gas").toDouble());
    view.rootObject()->setProperty("starCount",p.value("stars").toDouble());
    view.rootObject()->setProperty("brightStars",p.value("bright").toDouble());
    view.rootObject()->setProperty("sampleTime",p.value("time").toDouble());
    view.rootObject()->setProperty("dustStrength",p.value("dust").toDouble());
    // GALAXY_PREVIEW_HIDDEN=1: never map the window; grabWindow() then renders
    // offscreen, so renders work without a compositor (QT_QPA_PLATFORM=offscreen).
    if(qEnvironmentVariableIntValue("GALAXY_PREVIEW_HIDDEN")==0) view.show();
    if(p.isSet("record")) {
        auto *timer=new QTimer(&app);
        int *frame=new int(0);
        QObject::connect(timer,&QTimer::timeout,&app,[&,frame]{
            view.rootObject()->setProperty("sampleTime",*frame*p.value("record-step").toDouble());
            const auto file=p.value("record")+QString("/frame-%1.png").arg(*frame,4,10,QChar('0'));
            if(!view.grabWindow().save(file)) app.exit(1);
            if(++*frame>=p.value("record-frames").toInt()) app.quit();
        });
        timer->start(80);
    }
    if(p.isSet("audio-log")) {
        auto *log=new QTimer(&app);
        QObject::connect(log,&QTimer::timeout,&app,[&]{
            QString state;
            auto *sim=view.rootObject()->property("simulation").value<QObject*>();
            if(sim && QMetaObject::invokeMethod(sim,"audioState",Q_RETURN_ARG(QString,state))) { std::printf("%s\n",qPrintable(state)); std::fflush(stdout); }
        });
        log->start(1000);
    }
    if(p.isSet("frame-log")) {
        // Once a second: frames drawn, and the GPU time per frame as the GPU's own
        // timestamps measure it (QRhi::lastCompletedGpuTime; 0 where the backend has none)
        auto *sum=new double(0); auto *n=new int(0); auto *worst=new double(0); auto *frames=new int(0);
        QObject::connect(&view,&QQuickWindow::afterFrameEnd,&view,[&view,sum,n,worst,frames]{
            ++*frames;
#ifdef GALAXY_GPU_TIMING
            QRhiSwapChain *sc=view.swapChain();
            if(!sc) return;
            const double ms=sc->currentFrameCommandBuffer()->lastCompletedGpuTime()*1000.0;
            if(ms>0) { *sum+=ms; ++*n; *worst=std::max(*worst,ms); }
#else
            Q_UNUSED(view); Q_UNUSED(sum); Q_UNUSED(n); Q_UNUSED(worst);
#endif
        },Qt::DirectConnection);
        auto *t=new QTimer(&app);
        QObject::connect(t,&QTimer::timeout,&app,[sum,n,worst,frames]{
            std::printf("frames %d, GPU %.3f ms mean, %.3f ms worst (%d timed)\n",*frames,*n?*sum / *n:0.0,*worst,*n);
            std::fflush(stdout); *sum=0; *n=0; *worst=0; *frames=0;});
        t->start(1000);
    }
    if(p.isSet("bench")) QTimer::singleShot(int(p.value("after").toDouble()*1000),&app,[&]{
        std::vector<double> ms;
        for(int i=0;i<p.value("bench").toInt();++i) {
            QElapsedTimer t; t.start();
            const QImage img=view.grabWindow();
            ms.push_back(t.nsecsElapsed()/1e6);
            if(img.isNull()) { app.exit(1); return; }
        }
        std::sort(ms.begin(),ms.end());
        std::printf("bench: %zu frames, median %.2f ms, best %.2f ms\n",ms.size(),ms[ms.size()/2],ms.front());
        app.quit();
    });
    if(p.isSet("grab")) QTimer::singleShot(int(p.value("after").toDouble()*1000),&app,[&]{
        auto img=view.grabWindow(); bool ok=!img.isNull()&&img.save(p.value("grab"));
        std::printf("capture %s: %dx%d\n",ok?"saved":"failed",img.width(),img.height());app.exit(ok?0:1);
    });
    if(p.value("quit-after").toDouble()>0) QTimer::singleShot(int(p.value("quit-after").toDouble()*1000),&app,&QCoreApplication::quit);
    return app.exec();
}
