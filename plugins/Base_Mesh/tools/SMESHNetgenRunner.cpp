#include "../core/SmeshRuntime.h"

#include <QCoreApplication>
#include <QProcessEnvironment>
#include <QTextStream>
#include <QStringConverter>

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() != 4) return 2;
    SmeshRuntime::NetgenRequest request;
    if (!SmeshNetgenJobCodec::loadRequest(args.at(1), request))
        return 3;
    // This runner is used only for independent trials. Its process-local native
    // Mesh is discarded when the trial ends, including on forced cancellation.
    if (!request.meshSessionId.isEmpty()) return 4;
    QTextStream output(stdout, QIODevice::WriteOnly);
    output.setEncoding(QStringConverter::Utf8);
    const auto result = SmeshRuntime::runNetgen(request, args.at(3),
        [&output](const QString& line) { output << line << Qt::endl; });
    if (!SmeshNetgenJobCodec::saveResult(args.at(2), result))
        return 5;
    return result.ok ? 0 : 1;
}
