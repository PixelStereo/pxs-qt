// Writes the icons of an application from its painted logo: make_icons <dir>. The application builds it, with its own logo.hpp
// (app::appIconPixmap(int px)) and its name:
//   add_executable(make_icons EXCLUDE_FROM_ALL third_party/pxs-qt/tools/make_icons.cpp src/logo.cpp)
//   target_compile_definitions(make_icons PRIVATE PXS_ICON_NAME="krumb")
//   <dir>/<name>.iconset/*.png (iconutil -c icns), <dir>/<name>.png (512), <dir>/<name>.ico (PNG frames)
#include "logo.hpp"

#include <QBuffer>
#include <QDir>
#include <QGuiApplication>
#include <QFile>

int main(int argc, char** argv)
{
  QGuiApplication a(argc, argv);
  if(argc < 2)
    return 2;
  QDir out(argv[1]);
  out.mkpath(PXS_ICON_NAME ".iconset");
  const struct { int px; const char* name; } sets[] = {
      {16, "icon_16x16"}, {32, "icon_16x16@2x"}, {32, "icon_32x32"}, {64, "icon_32x32@2x"},
      {128, "icon_128x128"}, {256, "icon_128x128@2x"}, {256, "icon_256x256"}, {512, "icon_256x256@2x"},
      {512, "icon_512x512"}, {1024, "icon_512x512@2x"}};
  for(const auto& s : sets)
    app::appIconPixmap(s.px).save(out.filePath(QString(PXS_ICON_NAME ".iconset/%1.png").arg(s.name)));
  app::appIconPixmap(512).save(out.filePath(PXS_ICON_NAME ".png"));

  // An .ico holding PNG frames (Vista and later)
  const int sizes[] = {16, 24, 32, 48, 64, 128, 256};
  QList<QByteArray> frames;
  for(int s : sizes)
  {
    QByteArray b;
    QBuffer buf(&b);
    buf.open(QIODevice::WriteOnly);
    app::appIconPixmap(s).save(&buf, "PNG");
    frames << b;
  }
  QByteArray ico;
  const auto le16 = [&](int v) { ico.append(char(v & 255)).append(char(v >> 8 & 255)); };
  const auto le32 = [&](quint32 v) { le16(int(v & 0xFFFF)); le16(int(v >> 16)); };
  le16(0); le16(1); le16(int(frames.size()));
  quint32 offset = 6 + 16 * quint32(frames.size());
  for(int i = 0; i < frames.size(); i++)
  {
    ico.append(char(sizes[i] == 256 ? 0 : sizes[i])).append(char(sizes[i] == 256 ? 0 : sizes[i]));
    ico.append(char(0)).append(char(0));
    le16(1); le16(32);
    le32(quint32(frames[i].size()));
    le32(offset);
    offset += quint32(frames[i].size());
  }
  for(const auto& f : frames)
    ico.append(f);
  QFile f(out.filePath(PXS_ICON_NAME ".ico"));
  return f.open(QIODevice::WriteOnly) && f.write(ico) == ico.size() ? 0 : 1;
}
