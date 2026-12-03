// SPDX-License-Identifier: MIT
#include <QGuiApplication>
#include <QQuickView>
#include <QQuickItem>
#include <QQmlEngine>
#include <QCommandLineParser>
#include <QTimer>
#include <QImage>
#include <QRectF>
#include <cstdio>

int main(int argc,char **argv) {
    QGuiApplication app(argc,argv);
    QCoreApplication::setApplicationName("galaxy-preview");
    QCommandLineParser p; p.addHelpOption();
    p.addOptions({{"record","Save frames to an existing directory","directory"},{"qml","Galaxy.qml path","path"},{"grab","Save a frame and exit","path"},{"dust","Dust pulse strength","strength","1"},{"time","Fixed scene time in seconds (negative is live)","seconds","-1"},{"camera-orbit","Minutes per camera orbit (0 is fixed)","minutes","20"},{"speed","Simulation speed multiplier (0-4)","factor","1"},{"audio","How strongly the galaxies pulse to sound (0-2)","strength","1"},{"audio-test","With --time or --record: answer a made-up moving spectrum at this pace (120 is normal)","bpm","0"},{"audio-log","Print what the wallpaper hears, once a second"},{"focus","Frame one galaxy (0-15) from close up","index","-1"},{"focus-zoom","Magnification for --focus","factor","4"},{"canvas","Full picture rectangle in window pixels, for spanning tests","x,y,w,h"},{"record-step","Scene seconds between recorded frames","seconds","0.1"},{"record-frames","Number of frames to record","count","160"},{"size","Window dimensions","WxH","1280x720"},{"after","Capture delay in seconds","seconds","2"},{"quit-after","Exit after seconds","seconds","0"}});
    p.process(app);
    if(!p.isSet("qml")) p.showHelp(2);
    QQuickView view; view.setResizeMode(QQuickView::SizeRootObjectToView);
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
    view.rootObject()->setProperty("sampleTime",p.value("time").toDouble());
    view.rootObject()->setProperty("dustStrength",p.value("dust").toDouble());
    view.show();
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
    if(p.isSet("grab")) QTimer::singleShot(int(p.value("after").toDouble()*1000),&app,[&]{
        auto img=view.grabWindow(); bool ok=!img.isNull()&&img.save(p.value("grab"));
        std::printf("capture %s: %dx%d\n",ok?"saved":"failed",img.width(),img.height());app.exit(ok?0:1);
    });
    if(p.value("quit-after").toDouble()>0) QTimer::singleShot(int(p.value("quit-after").toDouble()*1000),&app,&QCoreApplication::quit);
    return app.exec();
}
