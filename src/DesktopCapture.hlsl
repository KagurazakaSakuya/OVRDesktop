// The desktop stays on the GPU: copy to an SRV, resample/rotate, then share with OpenVR.
Texture2D desktopImage : register(t0);
SamplerState linearClamp : register(s0);
cbuffer Params : register(b0) {
    float2 desktopSize;
    float2 cursorPosition;
    float2 outputSize;
    float rotation;
    float cursorVisible;
};
struct Vertex { float4 position:SV_POSITION; float2 uv:TEXCOORD0; };
Vertex vsMain(uint id:SV_VertexID) {
    Vertex v;
    v.uv=float2((id<<1)&2,id&2);
    v.position=float4(v.uv.x*2-1,1-v.uv.y*2,0,1);
    return v;
}
float4 psMain(Vertex v):SV_TARGET {
    float2 uv=v.uv;
    if (rotation==2) uv=float2(v.uv.y,1-v.uv.x);
    else if (rotation==3) uv=1-v.uv;
    else if (rotation==4) uv=float2(1-v.uv.y,v.uv.x);
    float3 color=desktopImage.Sample(linearClamp,uv).rgb;
    // A marker follows the actual OS cursor, including physical mouse movement.
    // Duplication may already include the native pointer; no touch cursor is injected.
    float2 delta=(v.uv-cursorPosition/desktopSize)*outputSize;
    float radius=length(delta);
    if (cursorVisible>0 && radius>4 && radius<9) {
        color=(radius<5.5 || radius>7.5) ? float3(0,0,0) : float3(0.2,1,0.9);
    }
    return float4(color,1);
}
