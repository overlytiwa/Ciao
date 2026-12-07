// SPDX-License-Identifier: MIT
// Video presentation shaders (Shader Model 5.0, compiled offline with fxc).
//
// Input planes are always bound as single-slice Texture2DArray views so the
// same shaders serve D3D11VA decoder texture arrays (slice selected through
// the view's FirstArraySlice) and uploaded/copied textures.
//
// The viewport shows one rectangle of the picture: all of it, or a crop.
// visible_origin/visible_scale map the viewport onto that rectangle, and
// every texture fetch of every filter is clamped to the centres of the
// rectangle's outermost texels (luma_bounds, chroma_bounds).  The filters
// therefore behave as if the rectangle's edge texels were repeated outwards:
// neither cut-off black bars nor the padding of a decoder surface reach the
// edge pixels.
//
// Luma filtering: Catmull-Rom bicubic evaluated with 9 bilinear fetches
// (weights combined per axis) for upscaling; 4-tap supersampling over the
// output pixel footprint for downscaling; plain bilinear near 1:1.

cbuffer present_constants : register(b0)
{
    float4 color_row0;      // rgb.r = dot(color_row0.xyz, ycbcr) + color_row0.w
    float4 color_row1;
    float4 color_row2;
    float2 luma_size;       // luma texture size in texels (including alignment padding)
    float2 visible_scale;   // shown rectangle size / texture size
    float2 visible_origin;  // top-left corner of the shown rectangle / texture size
    float filter_mode;      // 0 bilinear, 1 catmull-rom, 2 supersample
    float padding;
    float4 luma_bounds;     // xy smallest, zw largest texture coordinate of a luma fetch
    float4 chroma_bounds;   // the same for the chroma plane(s)
    float4 phone_body;      // screen width, height, corner radius, enabled
    float4 phone_screen;    // x, y, width, height within the body
    float4 phone_content;
    float4 phone_cutout;
    float4 phone_curves;    // screen radius, cutout radius, cutout kind, landscape
    float4 transition;      // blur amount and radius in output UV
    float4 hdr_signal;      // transfer: 0 SDR, 1 PQ, 2 HLG; BT.2020; peak nits; sample scale
};

Texture2DArray<float> luma_plane : register(t0);
Texture2DArray<float2> chroma_plane : register(t1);   // NV12 interleaved CbCr
Texture2DArray<float> cb_plane : register(t1);        // I420 Cb (aliases t1)
Texture2DArray<float> cr_plane : register(t2);        // I420 Cr
SamplerState linear_clamp : register(s0);

struct vs_output
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// Full-viewport triangle from the vertex id (no vertex buffer).
vs_output vs_fullscreen(uint vertex_id : SV_VertexID)
{
    vs_output output;
    float2 corner = float2((vertex_id << 1) & 2, vertex_id & 2);
    output.uv = corner;
    output.position = float4(corner * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return output;
}

// One bilinear luma fetch that never leaves the shown rectangle.
float sample_luma_bilinear(float2 uv)
{
    float2 inside = clamp(uv, luma_bounds.xy, luma_bounds.zw);
    return luma_plane.SampleLevel(linear_clamp, float3(inside, 0.0), 0.0);
}

float sample_luma_catmull_rom(float2 uv)
{
    float2 sample_position = uv * luma_size;
    float2 texel_center = floor(sample_position - 0.5) + 0.5;
    float2 f = sample_position - texel_center;

    float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    float2 w3 = f * f * (-0.5 + 0.5 * f);

    // the two middle taps of each axis are merged into one bilinear fetch
    float2 w12 = w1 + w2;
    float2 offset12 = w2 / w12;

    float2 position0 = (texel_center - 1.0) / luma_size;
    float2 position3 = (texel_center + 2.0) / luma_size;
    float2 position12 = (texel_center + offset12) / luma_size;

    float result = 0.0;
    result += sample_luma_bilinear(float2(position0.x, position0.y)) * w0.x * w0.y;
    result += sample_luma_bilinear(float2(position12.x, position0.y)) * w12.x * w0.y;
    result += sample_luma_bilinear(float2(position3.x, position0.y)) * w3.x * w0.y;
    result += sample_luma_bilinear(float2(position0.x, position12.y)) * w0.x * w12.y;
    result += sample_luma_bilinear(float2(position12.x, position12.y)) * w12.x * w12.y;
    result += sample_luma_bilinear(float2(position3.x, position12.y)) * w3.x * w12.y;
    result += sample_luma_bilinear(float2(position0.x, position3.y)) * w0.x * w3.y;
    result += sample_luma_bilinear(float2(position12.x, position3.y)) * w12.x * w3.y;
    result += sample_luma_bilinear(float2(position3.x, position3.y)) * w3.x * w3.y;
    return result;
}

// Average of four bilinear taps spread over the output pixel footprint
// (screen-space derivatives of the texture coordinate): area-like
// filtering when shrinking.  Derivatives are taken outside any branch.
float sample_luma_supersample(float2 uv, float2 step_x, float2 step_y)
{
    float result = sample_luma_bilinear(uv - step_x - step_y);
    result += sample_luma_bilinear(uv + step_x - step_y);
    result += sample_luma_bilinear(uv - step_x + step_y);
    result += sample_luma_bilinear(uv + step_x + step_y);
    return result * 0.25;
}

float sample_luma(float2 uv)
{
    float2 step_x = ddx(uv) * 0.25;
    float2 step_y = ddy(uv) * 0.25;
    float result = 0.0;
    [branch] if (filter_mode > 1.5)
    {
        result = sample_luma_supersample(uv, step_x, step_y);
    }
    else if (filter_mode > 0.5)
    {
        result = sample_luma_catmull_rom(uv);
    }
    else
    {
        result = sample_luma_bilinear(uv);
    }
    return result;
}

float4 to_rgb(float3 ycbcr)
{
    ycbcr *= hdr_signal.w;
    float3 rgb = float3(dot(color_row0.xyz, ycbcr) + color_row0.w,
                        dot(color_row1.xyz, ycbcr) + color_row1.w,
                        dot(color_row2.xyz, ycbcr) + color_row2.w);
    if (hdr_signal.x > 0.5)
    {
        float3 encoded=saturate(rgb);
        float3 linear_rgb;
        if (hdr_signal.x < 1.5)
        {
            // SMPTE ST 2084 EOTF: absolute display light in cd/m^2.
            float3 p=pow(encoded,1.0/78.84375);
            linear_rgb=10000.0*pow(max(p-0.8359375,0.0)/max(18.8515625-18.6875*p,1e-6),1.0/0.1593017578125);
        }
        else
        {
            // BT.2100 HLG inverse OETF and 1000-nit reference OOTF.
            float3 low=encoded*encoded/3.0;
            float3 high=(exp((encoded-0.55991073)/0.17883277)+0.28466892)/12.0;
            float3 scene=float3(encoded.r<=0.5?low.r:high.r,encoded.g<=0.5?low.g:high.g,encoded.b<=0.5?low.b:high.b);
            float luma=dot(scene,hdr_signal.y>0.5?float3(0.2627,0.6780,0.0593):float3(0.2126,0.7152,0.0722));
            linear_rgb=1000.0*scene*pow(max(luma,1e-6),0.2);
        }
        if (hdr_signal.y > 0.5)
        {
            // Linear-light Rec.2020 -> Rec.709; matrix values are colorimetry.
            linear_rgb=float3(dot(linear_rgb,float3(1.660491,-0.587641,-0.072850)),
                          dot(linear_rgb,float3(-0.124550,1.132900,-0.008349)),
                          dot(linear_rgb,float3(-0.018151,-0.100579,1.118730)));
        }
        linear_rgb=max(linear_rgb,0.0)/203.0;
        float luminance=dot(linear_rgb,float3(0.2126,0.7152,0.0722));
        float peak=max(hdr_signal.z/203.0,1.0);
        float mapped=luminance*(1.0+luminance/(peak*peak))/(1.0+luminance);
        linear_rgb=saturate(linear_rgb*(mapped/max(luminance,1e-7)));
        // Encode standard-range sRGB for the ordinary 8-bit swap chain.
        rgb=float3(linear_rgb.r<=0.0031308?12.92*linear_rgb.r:1.055*pow(linear_rgb.r,1.0/2.4)-0.055,
                   linear_rgb.g<=0.0031308?12.92*linear_rgb.g:1.055*pow(linear_rgb.g,1.0/2.4)-0.055,
                   linear_rgb.b<=0.0031308?12.92*linear_rgb.b:1.055*pow(linear_rgb.b,1.0/2.4)-0.055);
    }
    return float4(saturate(rgb), 1.0);
}

// Texture coordinate of this output pixel inside the shown rectangle.
float2 picture_uv(vs_output input)
{
    float2 screen_uv = phone_body.w > 0.5 ? (input.uv * phone_body.xy - phone_content.xy) / phone_content.zw : input.uv;
    return visible_origin + screen_uv * visible_scale;
}


float rounded_box(float2 p,float2 origin,float2 size,float radius)
{
    float2 q=abs(p-origin-size*0.5)-size*0.5+radius;
    return length(max(q,0.0))+min(max(q.x,q.y),0.0)-radius;
}
float4 frame_composite(vs_output input,float4 picture)
{
    if (phone_body.w < 0.5) return picture;
    float2 p=input.uv*phone_body.xy;
    float outer=rounded_box(p,0.0,phone_body.xy,phone_body.z);
    float aa=max(fwidth(outer),0.6);
    float2 content_uv=(p-phone_content.xy)/phone_content.zw;
    float in_content=step(0.0,content_uv.x)*step(content_uv.x,1.0)*step(0.0,content_uv.y)*step(content_uv.y,1.0);
    float3 rgb=picture.rgb*in_content;
    if (phone_curves.z > 0.5) {
        float camera=rounded_box(p,phone_cutout.xy,phone_cutout.zw,phone_curves.y);
        float coverage=1.0-smoothstep(-aa,aa,camera);
        rgb=lerp(rgb,float3(0.004,0.005,0.007),coverage);
    }
    float alpha=1.0-smoothstep(-aa,aa,outer);
    return float4(rgb,alpha);
}

float4 ps_nv12(vs_output input) : SV_Target
{
    float2 uv = picture_uv(input);
    [branch] if (transition.x > 0.005) {
        float3 color=0;
        [unroll] for(int y=-2;y<=2;++y) [unroll] for(int x=-2;x<=2;++x) {
            float weight=exp(-0.5*(x*x+y*y));
            float2 tap=uv+float2(x,y)*transition.yz*transition.x*visible_scale*0.65;
            float l=sample_luma_bilinear(tap);
            float2 c=chroma_plane.SampleLevel(linear_clamp,float3(clamp(tap,chroma_bounds.xy,chroma_bounds.zw),0),0);
            color+=float3(l,c)*weight;
        }
        return frame_composite(input,to_rgb(color/6.168924));
    }
    float luma = sample_luma(uv);
    float2 chroma_uv = clamp(uv, chroma_bounds.xy, chroma_bounds.zw);
    float2 chroma = chroma_plane.SampleLevel(linear_clamp, float3(chroma_uv, 0.0), 0.0);
    return frame_composite(input,to_rgb(float3(luma, chroma)));
}

float4 ps_i420(vs_output input) : SV_Target
{
    float2 uv = picture_uv(input);
    [branch] if (transition.x > 0.005) {
        float3 color=0;
        [unroll] for(int y=-2;y<=2;++y) [unroll] for(int x=-2;x<=2;++x) {
            float weight=exp(-0.5*(x*x+y*y));
            float2 tap=uv+float2(x,y)*transition.yz*transition.x*visible_scale*0.65;
            float2 c=clamp(tap,chroma_bounds.xy,chroma_bounds.zw);
            color+=float3(sample_luma_bilinear(tap),cb_plane.SampleLevel(linear_clamp,float3(c,0),0),cr_plane.SampleLevel(linear_clamp,float3(c,0),0))*weight;
        }
        return frame_composite(input,to_rgb(color/6.168924));
    }
    float luma = sample_luma(uv);
    float2 chroma_uv = clamp(uv, chroma_bounds.xy, chroma_bounds.zw);
    float cb = cb_plane.SampleLevel(linear_clamp, float3(chroma_uv, 0.0), 0.0);
    float cr = cr_plane.SampleLevel(linear_clamp, float3(chroma_uv, 0.0), 0.0);
    return frame_composite(input,to_rgb(float3(luma, cb, cr)));
}
