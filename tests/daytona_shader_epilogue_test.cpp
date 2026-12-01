#include "../src/probe/daytona_shader_vertex_eval.hpp"
#include "../src/probe/daytona_original_clip_depth_fit.hpp"
using namespace m2vr::daytona;
int main(){
    // Original shader computes position and another position-dependent
    // varying; all original operations except the position destination stay.
    const std::uint32_t shader[]{0xfffe0200u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x03000005u,0x800f0000u,0x90e40000u,0xa0e40000u,
        0x03000002u,0xc00f0000u,0x80e40000u,0xa0e40001u,
        0x02000001u,0xe00f0000u,0x80e40000u,0x0000ffffu};
    ShaderEpilogue p{};
    if(!BuildShaderEpilogue(shader,std::size(shader),256,p)||p.patched.size()!=std::size(shader)+16||
       p.spare_temp==0||p.spare_constant<2||p.patched[9]==shader[9]||
       p.patched[13]!=shader[13])return 1;
    ShaderConstants c{};c[0]={2,3,4,5};c[1]={1,2,3,4};
    ShaderAffineVec affine{};ShaderVec v{};
    if(!ShaderOutputAffine(p,c,affine)||!EvaluateShaderAffine(affine,{1,2,3,4},v)||
       v!=ShaderVec{3,8,15,24})return 2;
    const std::uint32_t matrix[]{0xfffe0200u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x03000014u,0xc00f0000u,0x90e40000u,0xa0e40000u,0x0000ffffu};
    if(!BuildShaderEpilogue(matrix,std::size(matrix),16,p)||p.spare_constant<4)return 3;
    c[0]={1,0,0,0};c[1]={0,1,0,0};c[2]={0,0,1,0};c[3]={0,0,0,1};
    if(!ShaderOutputAffine(p,c,affine)||!EvaluateShaderAffine(affine,{1,2,3,4},v)||
       v!=ShaderVec{1,2,3,4})return 4;
    auto bad=std::to_array(matrix);bad[7]|=0x2000u;
    if(BuildShaderEpilogue(bad.data(),bad.size(),16,p)||
       BuildShaderEpilogue(matrix,std::size(matrix),7,p))return 5;
    const std::uint32_t nonlinear[]{0xfffe0200u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x03000005u,0xc00f0000u,0x90e40000u,0x90e40000u,0x0000ffffu};
    if(!BuildShaderEpilogue(nonlinear,std::size(nonlinear),16,p)||ShaderOutputAffine(p,c,affine))return 6;
    const std::uint32_t vs3[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0002u,
        0x02000001u,0xe00f0002u,0x90e40000u,0x0000ffffu};
    if(!BuildShaderEpilogue(vs3,std::size(vs3),256,p)||p.position!=2||
       !ShaderOutputAffine(p,c,affine)||!EvaluateShaderAffine(affine,{1,2,3,4},v)||
       v!=ShaderVec{1,2,3,4})return 7;
    std::array<std::uint8_t,32> vertex{};
    const ShaderVec position{2,3,4,5};
    std::memcpy(vertex.data(),position.data(),16);
    if(!BuildShaderEpilogue(nonlinear,std::size(nonlinear),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{4,9,16,25})return 8;
    // POSITION output uses original UV and normalized D3DCOLOR.
    const std::uint32_t attributes[]{0xfffe0200u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x8000000au,0x900f0001u,
        0x0200001fu,0x80000005u,0x900f0002u,
        0x03000005u,0x800f0000u,0x90e40000u,0x90e40001u,
        0x03000002u,0xc00f0000u,0x80e40000u,0x90e40002u,0xffffu};
    const std::uint32_t color=0xffff00ffu;
    const float uv[2]{.25f,.5f};
    std::memcpy(vertex.data()+16,&color,4);std::memcpy(vertex.data()+24,uv,8);
    if(!BuildShaderEpilogue(attributes,std::size(attributes),16,p)||
       ShaderOutputAffine(p,c,affine)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{2.25f,.5f,4,6})return 9;
    // Undeclared/uninitialized temporary never passes a comparison.
    const std::uint32_t unknown[]{0xfffe0200u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0300000du,0xc00f0000u,0x80e40000u,0x90e40000u,0xffffu};
    if(!BuildShaderEpilogue(unknown,std::size(unknown),16,p)||
       EvaluateShaderVertex(p,c,vertex.data(),v))return 10;
    // Recover clipping planes in original game units, not metres.
    std::array<m2vr::drawprobe::SourceProjectionSample,6> points{};
    std::array<ShaderVec,6> clip{};
    for(unsigned i=0;i<6;++i){
        const float z=2.f+3.f*i;
        points[i].source_xyz={0,0,-z};
        clip[i]={0,0,2.f*(100.f/99.f)*(z-1.f),2.f*z};
    }
    auto fit=FitOriginalClipDepth(points.data(),clip.data(),points.size());
    if(!fit.valid||std::abs(fit.near_units-1.f)>.0001f||
       std::abs(fit.far_units-100.f)>.01f||std::abs(fit.w_scale-2.f)>.0001f)return 11;
    clip[3][2]*=.9f;
    if(FitOriginalClipDepth(points.data(),clip.data(),points.size()).valid)return 12;
    // Actual per-vertex scalar branch; original GPU receives the same
    // branch bytecode while CPU verifies only the executed position path.
    const std::uint32_t branching[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x02010029u,0x90000000u,0xa0000000u,
        0x02000001u,0xe00f0000u,0x90e40000u,
        0x0000002au,
        0x03000005u,0xe00f0000u,0x90e40000u,0xa0e40001u,
        0x0000002bu,0xffffu};
    c[0]={1,0,0,0};c[1]={2,2,2,2};
    if(!BuildShaderEpilogue(branching,std::size(branching),16,p)||!p.has_flow||
       ShaderOutputAffine(p,c,affine)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=position)return 13;
    c[0][0]=3;
    if(!EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{4,6,8,10})return 14;
    auto broken=std::to_array(branching);broken[18]=0u;
    if(BuildShaderEpilogue(broken.data(),broken.size(),16,p))return 15;
    const std::uint32_t boolean_branch[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x01000028u,0xe0000800u,
        0x02000001u,0xe00f0000u,0x90e40000u,
        0x0000002au,
        0x03000005u,0xe00f0000u,0x90e40000u,0xa0e40001u,
        0x0000002bu,0xffffu};
    ShaderBoolConstants bools{};
    if(!BuildShaderEpilogue(boolean_branch,std::size(boolean_branch),16,p)||
       !p.bool_used[0]||EvaluateShaderVertex(p,c,vertex.data(),v)||
       !EvaluateShaderVertex(p,c,vertex.data(),v,&bools)||v!=ShaderVec{4,6,8,10})return 16;
    bools[0]=true;
    if(!EvaluateShaderVertex(p,c,vertex.data(),v,&bools)||v!=position)return 17;
    // Original structured repeat and integer constant bank.
    const std::uint32_t repeat[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x05000030u,0xf00f0000u,3u,0u,1u,0u,
        0x02000001u,0x800f0000u,0x90e40000u,
        0x01000026u,0xf0000000u,
        0x03000002u,0x800f0000u,0x80e40000u,0xa0e40000u,
        0x00000027u,
        0x02000001u,0xe00f0000u,0x80e40000u,0xffffu};
    c[0]={1,1,1,1};
    if(!BuildShaderEpilogue(repeat,std::size(repeat),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{5,6,7,8})return 18;
    auto runaway=std::to_array(repeat);runaway[9]=256u;
    if(!BuildShaderEpilogue(runaway.data(),runaway.size(),16,p)||
       EvaluateShaderVertex(p,c,vertex.data(),v))return 19;
    const std::uint32_t subroutine[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x02000001u,0x800f0000u,0x90e40000u,
        0x01000019u,0xa0e41000u,
        0x02000001u,0xe00f0000u,0x80e40000u,
        0x0000001cu,
        0x0100001eu,0xa0e41000u,
        0x03000002u,0x800f0000u,0x80e40000u,0xa0e40000u,
        0x0000001cu,0xffffu};
    if(!BuildShaderEpilogue(subroutine,std::size(subroutine),16,p)||
       p.patched[15]!=0x03000009u||p.patched[31]!=0x0000001cu||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{3,4,5,6})return 20;
    auto no_label=std::to_array(subroutine);no_label[11]=0xa0e41001u;
    if(BuildShaderEpilogue(no_label.data(),no_label.size(),16,p))return 21;
    const std::uint32_t loop_break[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x02000001u,0x800f0000u,0x90e40000u,
        0x0200001bu,0xf0e40800u,0xf0e40000u,
        0x03000002u,0x800f0000u,0x80e40000u,0xa0e40000u,
        0x0203002du,0x80000000u,0xa0000001u,
        0x0000001du,
        0x02000001u,0xe00f0000u,0x80e40000u,0xffffu};
    ShaderIntConstants ints{};ints[0]={5,0,1,0};c[1]={4,0,0,0};
    if(!BuildShaderEpilogue(loop_break,std::size(loop_break),16,p)||
       EvaluateShaderVertex(p,c,vertex.data(),v)||
       !EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,&ints)||
       v!=ShaderVec{4,5,6,7})return 22;
    // MOVA and c[a0.x + offset] keep original GPU instructions and
    // reject any dynamic read of the four reserved eye constants.
    const std::uint32_t indirect[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x0200002eu,0xb0010000u,0xa0000000u,
        0x04000002u,0xe00f0000u,0x90e40000u,0xa0e42001u,0xb0000000u,
        0xffffu};
    c[0]={2,0,0,0};c[3]={4,5,6,7};
    if(!BuildShaderEpilogue(indirect,std::size(indirect),16,p)||!p.has_relative||
       ShaderOutputAffine(p,c,affine)||!EvaluateShaderVertex(p,c,vertex.data(),v)||
       v!=ShaderVec{6,8,10,12})return 23;
    c[0][0]=float(p.spare_constant-1);
    if(EvaluateShaderVertex(p,c,vertex.data(),v))return 24;
    c[0][0]=1.5f;
    if(EvaluateShaderVertex(p,c,vertex.data(),v))return 25;
    const std::uint32_t loop_address[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x02000001u,0x800f0000u,0x90e40000u,
        0x0200001bu,0xf0e40800u,0xf0e40000u,
        0x04000002u,0x800f0000u,0x80e40000u,0xa0e42000u,0xf0000800u,
        0x0000001du,
        0x02000001u,0xe00f0000u,0x80e40000u,0xffffu};
    ints[0]={2,1,2,0};c[1]={1,1,1,1};c[3]={3,3,3,3};
    if(!BuildShaderEpilogue(loop_address,std::size(loop_address),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,&ints)||
       v!=ShaderVec{6,7,8,9})return 26;
    ints[0]={2,1,12,0};
    if(EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,&ints))return 27;

    // VS3 SETP_GT p0.xy, v0, c0; IF p0.x; original GPU keeps
    // the predicate and branching tokens while POSITION is redirected.
    const std::uint32_t pred_branch[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x0301005eu,0xb0031000u,0x90e40000u,0xa0e40000u,
        0x01000028u,0xb0001000u,
        0x02000001u,0xe00f0000u,0x90e40000u,
        0x0000002au,
        0x03000005u,0xe00f0000u,0x90e40000u,0xa0e40001u,
        0x0000002bu,0xffffu};
    c[0]={1,4,0,0};c[1]={2,2,2,2};
    if(!BuildShaderEpilogue(pred_branch,std::size(pred_branch),16,p)||
       !p.has_flow||ShaderOutputAffine(p,c,affine)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=position||
       p.patched[8]!=pred_branch[8]||p.patched[12]!=pred_branch[12])return 28;
    c[0][0]=3;
    if(!EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{4,6,8,10})return 29;
    auto inverted=std::to_array(pred_branch);inverted[12]=0xbd001000u;
    if(!BuildShaderEpilogue(inverted.data(),inverted.size(),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=position)return 30;
    auto undefined=std::to_array(pred_branch);undefined[12]=0xb0aa1000u;
    if(!BuildShaderEpilogue(undefined.data(),undefined.size(),16,p)||
       EvaluateShaderVertex(p,c,vertex.data(),v))return 31;
    auto bad_pred=std::to_array(pred_branch);bad_pred[12]=0xb0e41000u;
    if(BuildShaderEpilogue(bad_pred.data(),bad_pred.size(),16,p))return 32;
    // BREAKP leaves the owning loop when its freshly compared scalar is true.
    const std::uint32_t predicate_loop[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x02000001u,0x800f0000u,0x90e40000u,
        0x01000026u,0xf0000000u,
        0x03000002u,0x800f0000u,0x80e40000u,0xa0e40000u,
        0x0303005eu,0xb0011000u,0x80000000u,0xa0000001u,
        0x01000060u,0xb0001000u,
        0x00000027u,
        0x02000001u,0xe00f0000u,0x80e40000u,0xffffu};
    ints[0]={5,0,1,0};c[0]={1,1,1,1};c[1]={4,0,0,0};
    if(!BuildShaderEpilogue(predicate_loop,std::size(predicate_loop),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,&ints)||
       v!=ShaderVec{4,5,6,7})return 33;
    // Conditional CALLNZ p0.x: both taken and not-taken paths.
    const std::uint32_t predicate_call[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x02000001u,0x800f0000u,0x90e40000u,
        0x0301005eu,0xb0011000u,0x90000000u,0xa0000000u,
        0x0200001au,0xa0e41000u,0xb0001000u,
        0x02000001u,0xe00f0000u,0x80e40000u,
        0x0000001cu,
        0x0100001eu,0xa0e41000u,
        0x03000002u,0x800f0000u,0x80e40000u,0xa0e40001u,
        0x0000001cu,0xffffu};
    c[0]={1,0,0,0};c[1]={1,1,1,1};
    if(!BuildShaderEpilogue(predicate_call,std::size(predicate_call),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{3,4,5,6})return 34;
    c[0][0]=3;
    if(!EvaluateShaderVertex(p,c,vertex.data(),v)||v!=position)return 35;

    // D3D9 predication token occurs between destination and sources.
    // p0.xyzw is component-wise; false lanes retain their previous values.
    const std::uint32_t predicated_mov[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x0301005eu,0xb00f1000u,0x90e40000u,0xa0e40000u,
        0x02000001u,0xe00f0000u,0x90e40000u,
        0x13000001u,0xe00f0000u,0xb0e41000u,0xa0e40001u,
        0xffffu};
    c[0]={1,4,3,6};c[1]={10,20,30,40};
    if(!BuildShaderEpilogue(predicated_mov,std::size(predicated_mov),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{10,3,30,5}||
       p.patched[14]!=predicated_mov[14]||p.patched[16]!=predicated_mov[16])return 36;
    auto pred_not=std::to_array(predicated_mov);pred_not[16]=0xbde41000u;
    if(!BuildShaderEpilogue(pred_not.data(),pred_not.size(),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{2,20,4,40})return 37;
    auto pred_undef=std::to_array(predicated_mov);pred_undef[8]=0xb0011000u;
    if(!BuildShaderEpilogue(pred_undef.data(),pred_undef.size(),16,p)||
       EvaluateShaderVertex(p,c,vertex.data(),v))return 38;
    // All lanes disabled: do not attempt an invalid indirect constant read.
    const std::uint32_t skip_relative[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x0301005eu,0xb0011000u,0x90000000u,0xa0000000u,
        0x02000001u,0xe00f0000u,0x90e40000u,
        0x14000001u,0xe00f0000u,0xb0001000u,0xa0e42001u,0xb0000000u,
        0xffffu};
    c[0][0]=3;
    if(!BuildShaderEpilogue(skip_relative,std::size(skip_relative),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=position)return 39;
    c[0][0]=1;
    if(EvaluateShaderVertex(p,c,vertex.data(),v))return 40;
    // VS3 sincos.xy, preserving z/w already in the temporary.
    const std::uint32_t trig[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x02000001u,0x800f0000u,0x90e40000u,
        0x02000025u,0x80030000u,0xa0000000u,
        0x02000001u,0xe00f0000u,0x80e40000u,0xffffu};
    c[0][0]=0;
    if(!BuildShaderEpilogue(trig,std::size(trig),16,p)||
       !EvaluateShaderVertex(p,c,vertex.data(),v)||v!=ShaderVec{1,0,4,5})return 41;
    c[0][0]=4;
    if(EvaluateShaderVertex(p,c,vertex.data(),v))return 42;
    // VS3 dcl_2d s0; texldl r0,c0,s0; mov o0,r0.
    const std::uint32_t texture_shader[]{0xfffe0300u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x0200001fu,0x90000000u,0xa00f0800u,
        0x0300005fu,0x800f0000u,0xa0e40000u,0xa0e40800u,
        0x02000001u,0xe00f0000u,0x80e40000u,0xffffu};
    ShaderTextures tex{};
    tex[0].width=2;tex[0].height=2;
    tex[0].texels={{1,2,3,4},{5,6,7,8},{9,10,11,12},{13,14,15,16}};
    c[0]={.75f,.25f,0,0};
    if(!BuildShaderEpilogue(texture_shader,std::size(texture_shader),16,p)||
       !p.has_texture||!p.sampler_used[0]||ShaderOutputAffine(p,c,affine)||
       EvaluateShaderVertex(p,c,vertex.data(),v)||
       !EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,nullptr,&tex)||
       v!=ShaderVec{5,6,7,8})return 43;
    c[0]={.5f,.25f,0,0};
    if(EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,nullptr,&tex))return 44;
    c[0]={-.5f,1.5f,0,0};
    if(!EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,nullptr,&tex)||
       v!=ShaderVec{9,10,11,12})return 45;
    c[0][3]=1;
    if(EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,nullptr,&tex))return 46;
    tex[0]={};tex[0].unbound=true;
    if(!EvaluateShaderVertex(p,c,vertex.data(),v,nullptr,nullptr,&tex)||
       v!=ShaderVec{0,0,0,1})return 47;
    return 0;
}
