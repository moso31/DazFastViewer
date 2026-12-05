#pragma once
#include "editor/ragdoll_markers.h"
#include <epoxy/gl.h>
#include <epoxy/wgl.h>
#include <array>
#include <numbers>
#include <string_view>

namespace dfv::editor {
class RagdollMarkerDraw {
  static constexpr std::wstring_view glyphs=L"0123456789·位向锁角";
  GLuint font_=0;
  int pixels_=0,baseline_=0;
  std::array<int,glyphs.size()> widths_{};

  void prepare_font(HDC dc,int pixels){
    if(font_&&pixels_==pixels)return;
    release();pixels_=pixels;
    HFONT font=CreateFontW(-pixels,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
      OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,FF_DONTCARE,L"Microsoft YaHei UI");
    if(!font)return;
    const auto previous=SelectObject(dc,font);
    TEXTMETRICW metrics{};GetTextMetricsW(dc,&metrics);baseline_=(metrics.tmAscent-metrics.tmDescent)/2;
    font_=glGenLists(GLsizei(glyphs.size()));
    if(font_)for(size_t i=0;i<glyphs.size();++i){
      SIZE size{};GetTextExtentPoint32W(dc,&glyphs[i],1,&size);widths_[i]=size.cx;
      wglUseFontBitmapsW(dc,glyphs[i],1,font_+GLuint(i));
    }
    SelectObject(dc,previous);DeleteObject(font);
  }
  static void disc(ir::Vec2 center,float radius){
    static const auto circle=[]{
      std::array<ir::Vec2,33> points{};
      for(size_t i=0;i<points.size();++i){const auto a=2*std::numbers::pi_v<float>*float(i)/32;points[i]={std::cos(a),std::sin(a)};}
      return points;
    }();
    glBegin(GL_TRIANGLE_FAN);glVertex2f(center.x,center.y);
    for(auto p:circle)glVertex2f(center.x+p.x*radius,center.y+p.y*radius);
    glEnd();
  }
public:
  void release(){if(font_)glDeleteLists(font_,GLsizei(glyphs.size()));font_=0;}
  void draw(HDC dc,const RagdollMarkerFrame &frame){
    if(frame.markers.empty())return;
    prepare_font(dc,std::max(1,int(std::round(12*frame.radius/11))));
    glPushAttrib(GL_ALL_ATTRIB_BITS);glUseProgram(0);
    glDisable(GL_TEXTURE_2D);glDisable(GL_DEPTH_TEST);glDisable(GL_LIGHTING);glDisable(GL_CULL_FACE);glDisable(GL_BLEND);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glMatrixMode(GL_PROJECTION);glPushMatrix();glLoadIdentity();glOrtho(0,frame.width,frame.height,0,-1,1);
    glMatrixMode(GL_MODELVIEW);glPushMatrix();glLoadIdentity();
    for(const auto &m:frame.markers){
      const bool held=std::any_of(m.nodes.begin(),m.nodes.end(),[](auto n){return n.mode!=runtime::RagdollLock::free;});
      if(held)glColor3ub(48,128,92);else glColor3ub(226,230,235);
      disc(m.center,frame.radius);
      if(held)glColor3ub(215,237,227);else glColor3ub(48,56,66);
      disc(m.center,frame.radius*(held?9.f:10.f)/11.f);
      if(font_){
        const auto label=m.nodes.size()==1?std::wstring(1,glyphs[10+int(m.nodes.front().mode)]):std::to_wstring(m.nodes.size());
        int width=0;for(auto c:label)width+=widths_[glyphs.find(c)];
        if(held)glColor3ub(23,62,46);else glColor3ub(255,255,255);
        glWindowPos2i(int(m.center.x)-width/2,frame.height-int(m.center.y)-baseline_);
        for(auto c:label)glCallList(font_+GLuint(glyphs.find(c)));
      }
    }
    glPopMatrix();glMatrixMode(GL_PROJECTION);glPopMatrix();glPopAttrib();
  }
};
}
