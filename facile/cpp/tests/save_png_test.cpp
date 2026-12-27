#include "facile/ui/image.hpp"
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>
int main() {
  facile::ui::Image img; img.width=3; img.height=2; img.rgba.resize(24);
  for (int i=0;i<6;++i){ img.rgba[i*4+0]=i*10; img.rgba[i*4+1]=i*10+1; img.rgba[i*4+2]=i*10+2; img.rgba[i*4+3]=255; }
  std::filesystem::path p = std::filesystem::temp_directory_path() / "facile_save_png_test.png";
  std::string err; bool ok = facile::ui::save_png(p, img, &err); if(!ok){ std::cerr<<"save failed "<<err<<"\n"; return 1; }
  facile::ui::Image back; ok = facile::ui::load_png(p, back, &err); if(!ok){ std::cerr<<"load failed "<<err<<"\n"; return 1; }
  if (back.width!=3||back.height!=2||back.rgba!=img.rgba){ std::cerr<<"roundtrip mismatch "<<back.width<<"x"<<back.height<<" size "<<back.rgba.size()<<"\n"; return 1; }
  std::filesystem::remove(p); std::cout<<"save_png roundtrip ok\n"; return 0;
}