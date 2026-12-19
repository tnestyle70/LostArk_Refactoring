#pragma once
#ifndef LOSTARK_SHARED_MACROS_H
#define LOSTARK_SHARED_MACROS_H

// 공개 헤더에서 타입의 이름 공간을 열고 닫는다. 런타임 라이브러리를 요구하지 않는다.
#define NS_BEGIN(name) namespace name {
#define NS_END }

#endif
