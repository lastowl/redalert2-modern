// SPDX-License-Identifier: GPL-3.0-or-later
// <atlbase.h> for the native YR build (lane P113): llvm-mingw has no ATL. Since ra2-decomp 3b739e32,
// webbrowser.cpp keeps its IWOLBrowser in an ATL::CComPtr (init.cpp also includes the header and
// uses nothing from it). This is the part of ATL 3.0's CComPtr those units use: a COM pointer
// that releases what it holds; &ptr hands out the slot for CoCreateInstance. As VC6's
// atlbase.h, the header ends with using namespace ATL.
#pragma once
#include <ole2.h>

namespace ATL {

template <class T>
class CComPtr
{
	public:
		CComPtr(void) : p(NULL) {}
		CComPtr(T * lp) : p(lp) { if (p != NULL) p->AddRef(); }
		CComPtr(CComPtr const & lp) : p(lp.p) { if (p != NULL) p->AddRef(); }
		~CComPtr(void) { if (p != NULL) p->Release(); }

		void Release(void) { T * t = p; if (t != NULL) { p = NULL; t->Release(); } }
		operator T * (void) const { return p; }
		T & operator * (void) const { return *p; }
		T ** operator & (void) { return &p; }
		T * operator -> (void) const { return p; }
		bool operator ! (void) const { return p == NULL; }
		T * operator = (T * lp) { if (lp != NULL) lp->AddRef(); if (p != NULL) p->Release(); p = lp; return p; }
		T * operator = (CComPtr const & lp) { return *this = lp.p; }

		T * p;
};

}

using namespace ATL;
