// probe-only stand-in for glog 0.3.5, v2: LOG(...) yields an lvalue std::ostream&
#pragma once
#include <ostream>
#include <sstream>
namespace google {
struct NullStream : std::ostringstream {};
inline std::ostream &null_stream() { static thread_local NullStream s; s.str(std::string()); s.clear(); return s; }
enum LogSeverity { INFO, WARNING, ERROR, FATAL, GLOG_INFO = INFO, GLOG_WARNING, GLOG_ERROR, GLOG_FATAL };
inline void FlushLogFiles(LogSeverity) {}
}
#define LOG(s) ::google::null_stream()
#define LOG_IF(s,c) ::google::null_stream()
#define LOG_EVERY_N(s,n) ::google::null_stream()
#define LOG_FIRST_N(s,n) ::google::null_stream()
#define VLOG(n) ::google::null_stream()
#define VLOG_IS_ON(n) false
#define DLOG(s) ::google::null_stream()
#define CHECK(c) if (!(c)) ::google::null_stream()
#define DCHECK(c) if (false) ::google::null_stream()
#define CHECK_EQ(a,b) CHECK((a)==(b))
#define CHECK_NE(a,b) CHECK((a)!=(b))
#define CHECK_LT(a,b) CHECK((a)<(b))
#define CHECK_LE(a,b) CHECK((a)<=(b))
#define CHECK_GT(a,b) CHECK((a)>(b))
#define CHECK_GE(a,b) CHECK((a)>=(b))
#define DCHECK_EQ(a,b) DCHECK((a)==(b))
#define DCHECK_NE(a,b) DCHECK((a)!=(b))
#define DCHECK_LT(a,b) DCHECK((a)<(b))
#define DCHECK_LE(a,b) DCHECK((a)<=(b))
#define DCHECK_GT(a,b) DCHECK((a)>(b))
#define DCHECK_GE(a,b) DCHECK((a)>=(b))
using google::INFO; using google::WARNING; using google::ERROR; using google::FATAL;
