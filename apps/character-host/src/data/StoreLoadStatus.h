#pragma once

// The result of the store's existing load, never a second diagnostic parse.
enum class StoreLoadStatus
{
    NotLoaded,
    Missing,
    Loaded,
    Error,
};
