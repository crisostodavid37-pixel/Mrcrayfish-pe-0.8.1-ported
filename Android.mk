LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE    := furniture_native
LOCAL_SRC_FILES := main.cpp
LOCAL_LDLIBS    := -llog -ldl
LOCAL_CPPFLAGS  := -std=c++11 -fno-rtti -fno-exceptions -fvisibility=hidden
include $(BUILD_SHARED_LIBRARY)
