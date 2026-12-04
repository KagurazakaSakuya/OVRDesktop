#pragma once
#include "Common.h"
#include <vector>

// Keep the resource alive across hover changes. Raw-image uploads are asynchronous
// in SteamVR and can briefly remove the old image while loading its replacement.
class PanelTexture {
    ComPtr<ID3D11Device> device_;
    mutable ComPtr<ID3D11Texture2D> texture_;
    ComPtr<ID3D11DeviceContext> context_;
    UINT width_,height_;
    void ensureTexture() const {
        if(texture_) return;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=width_; desc.Height=height_; desc.MipLevels=1; desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1;
        desc.Usage=D3D11_USAGE_DEFAULT;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
        check(device_->CreateTexture2D(&desc,nullptr,&texture_),"Create persistent panel texture");
    }
public:
    PanelTexture(ID3D11Device* device,UINT width,UINT height):device_(device),width_(width),height_(height) {
        device->GetImmediateContext(&context_);
    }
    bool allocated() const { return bool(texture_); }
    ID3D11Texture2D* texture() const { ensureTexture(); return texture_.Get(); }
    void upload(const std::vector<unsigned char>& pixels) {
        if(pixels.size()!=size_t(width_)*height_*4) throw std::runtime_error("Panel pixel size mismatch");
        context_->UpdateSubresource(texture(),0,nullptr,pixels.data(),width_*4,0);
        context_->Flush();
    }
    void upload(const std::vector<unsigned char>& pixels,const std::vector<RECT>& regions) {
        if(pixels.size()!=size_t(width_)*height_*4) throw std::runtime_error("Panel pixel size mismatch");
        for(const auto& rect:regions) {
            if(rect.left<0 || rect.top<0 || rect.right>LONG(width_) || rect.bottom>LONG(height_) ||
               rect.left>=rect.right || rect.top>=rect.bottom) throw std::runtime_error("Panel update bounds mismatch");
            D3D11_BOX box{UINT(rect.left),UINT(rect.top),0,UINT(rect.right),UINT(rect.bottom),1};
            context_->UpdateSubresource(texture(),0,&box,pixels.data()+(size_t(rect.top)*width_+rect.left)*4,width_*4,0);
        }
        if(!regions.empty()) context_->Flush();
    }
    void submit(vr::VROverlayHandle_t overlay) {
        vr::Texture_t submitted{texture(),vr::TextureType_DirectX,vr::ColorSpace_Gamma};
        checkOverlay(vr::VROverlay()->SetOverlayTexture(overlay,&submitted),"Submit panel texture");
    }
};
