#pragma once
#include "game.h"
#define S3_HAS(member) (VICTORY_GAME_API_HAS(api_, member) && api_->member)
#define S3_CALL(feature, member, ...) \
    (available(feature) && S3_HAS(member) ? api_->member(__VA_ARGS__) : VICTORY_GAME_UNAVAILABLE)
