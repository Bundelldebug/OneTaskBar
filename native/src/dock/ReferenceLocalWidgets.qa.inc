// Offscreen GPU snapshots. Called solely by an explicit QA entry point with a report folder.
// No desktop capture, live process sampling, real tasks, calendar, or usage history are read.
namespace otb::reference_local {
namespace {
bool ExportFace(const std::string& kind,const std::wstring& file){
    auto& g=Graphics::Instance();if(!g.D2D()||!g.Wic())return false;
    Com<ID2D1DeviceContext> dc;Com<ID2D1Bitmap1> target,read;
    const UINT width=304,compactH=38,panelH=UINT(Height(kind)),height=compactH+6+panelH;
    auto px=D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED);
    auto shape=D2D1::SizeU(width,height);
    if(FAILED(g.D2D()->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,dc.Put())))return false;
    auto out=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,px,96,96);
    if(FAILED(dc->CreateBitmap(shape,nullptr,0,&out,target.Put())))return false;
    dc->SetTarget(target.Get());dc->BeginDraw();dc->Clear(D2D1::ColorF(0x090A0C));const auto ink=D2D1::ColorF(0xFFFFFF);Paint paint(dc.Get(),width,ink);
    if(!paint.b){dc->EndDraw();return false;}
    const auto badge=Compact(kind);float pill=std::clamp(draw::TextWidth(badge,12,DWRITE_FONT_WEIGHT_SEMI_BOLD)+42.f,64.f,250.f),l=(width-pill)/2;
    paint.box(l,5,l+pill,34,14.5f,D2D1::ColorF(0x1B1C20));paint.icon(Glyph(kind),l+16,19,paint.white,13);
    paint.txt(badge,l+27,5,l+pill-8,34,12,paint.white,true);
    dc->SetTransform(D2D1::Matrix3x2F::Translation(0,44));
    paint.box(0,0,width,panelH,16,D2D1::ColorF(0x191B20));Draw(dc.Get(),kind,width,panelH,ink);
    if(FAILED(dc->EndDraw()))return false;dc->SetTarget(nullptr);
    auto in=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,px,96,96);
    if(FAILED(dc->CreateBitmap(shape,nullptr,0,&in,read.Put()))||FAILED(read->CopyFromBitmap(nullptr,target.Get(),nullptr)))return false;
    D2D1_MAPPED_RECT mapped{};if(FAILED(read->Map(D2D1_MAP_OPTIONS_READ,&mapped)))return false;
    Com<IWICStream> stream;Com<IWICBitmapEncoder> encoder;Com<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
    bool ok=SUCCEEDED(g.Wic()->CreateStream(stream.Put()))&&SUCCEEDED(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE))&&
        SUCCEEDED(g.Wic()->CreateEncoder(GUID_ContainerFormatPng,nullptr,encoder.Put()))&&SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache))&&
        SUCCEEDED(encoder->CreateNewFrame(frame.Put(),nullptr))&&SUCCEEDED(frame->Initialize(nullptr))&&SUCCEEDED(frame->SetSize(width,height))&&
        SUCCEEDED(frame->SetPixelFormat(&format))&&IsEqualGUID(format,GUID_WICPixelFormat32bppBGRA)&&
        SUCCEEDED(frame->WritePixels(height,mapped.pitch,height*mapped.pitch,mapped.bits))&&SUCCEEDED(frame->Commit())&&SUCCEEDED(encoder->Commit());
    read->Unmap();return ok;
}
}
bool CheckImages(std::string& report){
    wchar_t folder[32768]{};if(!GetEnvironmentVariableW(L"ONETASKBAR_REPORT_FOLDER",folder,32768))return false;
    auto& m=meter();if(usageLoaded||m.thread.joinable()||!events.empty()||!done.empty()||!tasks.empty())return false;
    int d=key(today()),oldSelected=selected;selected=d;
    events={{d,540,585,L"프로젝트 리뷰",false},{d,790,830,L"실험 정리",false},{d,960,990,L"팀 미팅",false}};
    tasks={L"파형 비교",L"센서 데이터 정리",L"보고서 검토"};done={{L"테스트 환경 준비",d,510}};
    m.rank={{L"Code",24.5},{L"Browser",16.3},{L"Terminal",7.1},{L"Music",2.0},{L"Explorer",.4}};m.cpu=55.8;
    auto& hrs=m.time[d];hrs[8][L"Editor"]=900;hrs[9][L"Editor"]=1900;hrs[10][L"Browser"]=1250;hrs[13][L"Editor"]=2400;hrs[14][L"Music"]=800;
    bool ok=true;for(const std::string k:{"calendar","todo","apps","screentime","timeline"}){
        bool got=ExportFace(k,std::wstring(folder)+L"\\local-fixture-"+std::wstring(k.begin(),k.end())+L".png");report+=(got?"PASS ":"FAIL ")+k+" offscreen real renderer\n";ok&=got;}
    m.time.clear();m.cpu=-1;m.rank.clear();events.clear();tasks.clear();done.clear();selected=oldSelected;return ok;
}
}
