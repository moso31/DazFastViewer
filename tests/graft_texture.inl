// 与 texture-statistics.zip 中 measure.frequency 的分窗和径向频带一致。
// 平面灰阶试片没有透明或过曝像素，固定 64×64 窗做两次一维离散傅里叶变换。
std::array<double,4> graft_bands(std::span<const unsigned char> pixels,int n){
  constexpr int w=64;
  using Complex=std::complex<double>;
  Complex kernel[w][w],rows[w][w];
  double ramp[w],den=0;
  for(int i=0;i<w;++i){
    ramp[i]=i-(w-1)*.5;
    den+=w*ramp[i]*ramp[i];
    const double hann=.5-.5*std::cos(2*std::numbers::pi*i/(w-1));
    for(int k=0;k<w;++k)kernel[k][i]=std::polar(hann,-2*std::numbers::pi*k*i/w);
  }
  std::array<double,4> result{};
  int count=0;
  for(int y=0;y<n;y+=w)for(int x=0;x<n;x+=w){
    double light[w][w],mean=0,a=0,b=0;
    for(int j=0;j<w;++j)for(int i=0;i<w;++i){
      const double v=pixels[3*((y+j)*n+x+i)]/255.;
      const double l=std::log(.01+std::pow((v+.055)/1.055,2.4));
      light[j][i]=l;mean+=l;a+=ramp[i]*l;b+=ramp[j]*l;
    }
    double sum=0;
    for(int j=0;j<w;++j)for(int i=0;i<w;++i){
      auto &l=light[j][i];
      l-=mean/(w*w)+(ramp[i]*a+ramp[j]*b)/den;
      sum+=l*l;
    }
    if(sum<w*w*.025*.025)continue;
    for(int j=0;j<w;++j)for(int k=0;k<w;++k){
      Complex v{};
      for(int i=0;i<w;++i)v+=light[j][i]*kernel[k][i];
      rows[k][j]=v;
    }
    std::array<double,4> energy{};
    double total=0;
    for(int k=0;k<w;++k)for(int l=0;l<w;++l){
      const int u=std::min(k,w-k),v=std::min(l,w-l),r2=u*u+v*v;
      if(r2<2*2||r2>32*32)continue;
      Complex f{};
      for(int j=0;j<w;++j)f+=rows[k][j]*kernel[l][j];
      energy[r2>16*16?0:r2>8*8?1:r2>4*4?2:3]+=std::norm(f);
      total+=std::norm(f);
    }
    if(total<=1.e-12)continue;
    for(int i=0;i<4;++i)result[i]+=100*energy[i]/total;
    ++count;
  }
  require(count>=n*n/(2*w*w),"附件纹理缺少足够的有效对比度");
  for(auto &v:result)v/=count;
  return result;
}

// 在同一盏斜光下读取实际细分网格的法线。只输出无贴图的平面灰阶试片，
// 对应压缩包中 measure.read / frequency / field_stats 的 RGB 输入。
void graft_texture(const std::filesystem::path &directory){
  if(!directory.empty())std::filesystem::create_directories(directory);
  std::array<double,4> mean{};
  constexpr int n=512;
  for(const bool gp:{false,true})for(const int width:{8,16}){
    auto s=plane(Zone::genital);
    for(auto &v:s.positions)v=v*(width/16.f);
    s.rest=s.positions;
    s.graft={gp?GraftKind::golden_palace:GraftKind::g8_female,{-11,-19,-3},{1,0,0},{0,1,0}};
    for(auto &face:s.faces)face.graft_area=gp?GraftArea::majora:GraftArea::automatic;
    auto c=camera(width*.00125f);
    c.width=c.height=192;
    const auto detail=refine(s,{},c,{defaults});
    const auto light=unit(P{.83f,.46f,-.30f});
    std::vector<unsigned char> pixels(n*n*3);
    for(size_t i=0;i<detail.positions.size();++i){
      const auto p=detail.positions[i];
      const int x=std::lround(p.x*(1000*n/width))+n/2,y=std::lround(p.y*(1000*n/width))+n/2;
      if(x<0||x>=n||y<0||y>=n)continue;
      const float value=.035f+.55f*std::max(0.f,dot(light,detail.normals[i]));
      const int grey=std::lround(255*(1.055f*std::pow(value,1.f/2.4f)-.055f));
      std::fill_n(pixels.data()+3*(y*n+x),3,grey);
    }
    require(std::find(pixels.begin(),pixels.end(),0)==pixels.end(),"纹理试片未覆盖全部采样点");
    const auto bands=graft_bands(pixels,n);
    for(int i=0;i<4;++i)mean[i]+=.25*bands[i];
    if(directory.empty())continue;
    const auto name=std::string(gp?"gp-":"g8-")+std::to_string(width);
    std::ofstream out(directory/(name+".ppm"),std::ios::binary);
    out<<"P6\n"<<n<<" "<<n<<"\n255\n";
    out.write(reinterpret_cast<const char*>(pixels.data()),pixels.size());
    require(out.good(),"纹理试片写入失败");
    std::cout<<name<<" bands (%)";
    for(double v:bands)std::cout<<" "<<v;
    std::cout<<'\n';
  }
  // stats.json 中 A–H 每张图等权。容差供固定灯光下的两种取景回归使用。
  constexpr double reference[]={11.342,24.992,26.062,37.604};
  for(int i=0;i<4;++i)require(std::abs(mean[i]-reference[i])<6,"附件明暗频带失衡，检查短沟与宽褶");
}
