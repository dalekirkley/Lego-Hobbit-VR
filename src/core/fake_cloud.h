#pragma once
// dev.test_profile: a stand-in for Steam's cloud storage that keeps its files
// in a plain folder. The game saves only through this interface, so a test run
// with the stand-in cannot reach the player's real saves. The real interface is
// never called in that mode.
//
// Layout: ISteamRemoteStorage version 006 (the one named in the game's
// steam_api.dll). The order of the virtual functions is the contract.
#include <cstdint>
#include <string>

namespace lhobvr {

class FakeCloud {
public:
    explicit FakeCloud(std::string dir) : dir_(std::move(dir)) {}

    virtual bool FileWrite(const char* name, const void* data, int32_t size);       // 0
    virtual int32_t FileRead(const char* name, void* data, int32_t size);           // 1
    virtual bool FileForget(const char* name);                                      // 2
    virtual bool FileDelete(const char* name);                                      // 3
    virtual uint64_t FileShare(const char*) { return 0; }                           // 4
    virtual bool SetSyncPlatforms(const char*, int32_t) { return true; }            // 5
    virtual bool FileExists(const char* name);                                      // 6
    virtual bool FilePersisted(const char* name) { return FileExists(name); }       // 7
    virtual int32_t GetFileSize(const char* name);                                  // 8
    virtual int64_t GetFileTimestamp(const char* name);                             // 9
    virtual int32_t GetSyncPlatforms(const char*) { return -1; }                    // 10
    virtual int32_t GetFileCount();                                                 // 11
    virtual const char* GetFileNameAndSize(int index, int32_t* size);               // 12
    virtual bool GetQuota(int32_t* total, int32_t* available);                      // 13
    virtual bool IsCloudEnabledForAccount() { return true; }                        // 14
    virtual bool IsCloudEnabledForApp() { return true; }                            // 15
    virtual void SetCloudEnabledForApp(bool) {}                                     // 16
    // Anything later would be a call we did not expect: stop the test run.
    virtual void Stop17(); virtual void Stop18(); virtual void Stop19(); virtual void Stop20();
    virtual void Stop21(); virtual void Stop22(); virtual void Stop23(); virtual void Stop24();
    virtual void Stop25(); virtual void Stop26(); virtual void Stop27(); virtual void Stop28();
    virtual void Stop29(); virtual void Stop30(); virtual void Stop31(); virtual void Stop32();
    virtual void Stop33(); virtual void Stop34(); virtual void Stop35(); virtual void Stop36();

private:
    std::string Path(const char* name) const;  // empty for a name we refuse
    std::string dir_;
    std::string lastName_;
};

}  // namespace lhobvr
