// SPDX-License-Identifier: GPL-2.0-or-later
#include "stereo_packet.hpp"
#include <fstream>
#include <iterator>
int main(int argc,char** argv){
    if(argc!=2)return 1;
    std::ifstream f(argv[1],std::ios::binary);
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)),{});
    model2vr_mame::StereoPacket p;
    if(!model2vr_mame::ReadStereoPacket(bytes.data(),bytes.size(),p))return 2;
    if(p.frame!=42||p.total!=2||p.selected!=1||p.triangles.size()!=1)return 3;
    std::array<std::uint8_t,4> color{};
    if(!model2vr_mame::SolidColor(p.material,3,128,color)||color!=std::array<std::uint8_t,4>{17,91,203,255})return 8;
    const auto& t=p.triangles.front();
    if(!p.source_depth||t.vertices[0].source_z!=10.f)return 9;
    if(p.layer_width!=496||p.layer_height!=384||p.background.size()!=496u*384u*4u||
       p.foreground.size()!=p.background.size()||p.background[0]!=0x11||
       p.foreground[0]!=0xa1||p.foreground[3]!=255||p.foreground[403]!=0)return 10;
    auto bad_plane=bytes;bad_plane.back()=128;
    if(model2vr_mame::ReadStereoPacket(bad_plane.data(),bad_plane.size(),p))return 11;
    if(t.polygon||t.bucket!=2||t.window!=1||t.texture[3]!=3||t.luma!=128||t.lod!=1||
       t.vertices[0].clip[0]==t.vertices[0].clip[1])return 4;
    if(model2vr_mame::ReadStereoPacket(bytes.data(),bytes.size()-1,p)||p.frame!=42)return 5;
    auto invalid=bytes;invalid[28]=2;
    if(model2vr_mame::ReadStereoPacket(invalid.data(),invalid.size(),p))return 6;
    invalid=bytes;
    invalid[52]=0;invalid[53]=0;invalid[54]=128;invalid[55]=127;
    if(model2vr_mame::ReadStereoPacket(invalid.data(),invalid.size(),p))return 7;
    return 0;
}
