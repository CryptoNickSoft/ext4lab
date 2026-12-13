#pragma once
#include <cstdint>
#include <cstddef>

namespace e4t {

#pragma pack(push, 1)

struct SuperBlock {
    uint32_t s_inodes_count;
    uint32_t s_blocks_count_lo;
    uint32_t s_r_blocks_count_lo;
    uint32_t s_free_blocks_count_lo;
    uint32_t s_free_inodes_count;
    uint32_t s_first_data_block;
    uint32_t s_log_block_size;
    uint32_t s_log_cluster_size;
    uint32_t s_blocks_per_group;
    uint32_t s_clusters_per_group;
    uint32_t s_inodes_per_group;
    uint32_t s_mtime;
    uint32_t s_wtime;
    uint16_t s_mnt_count;
    int16_t  s_max_mnt_count;
    uint16_t s_magic;
    uint16_t s_state;
    uint16_t s_errors;
    uint16_t s_minor_rev_level;
    uint32_t s_lastcheck;
    uint32_t s_checkinterval;
    uint32_t s_creator_os;
    uint32_t s_rev_level;
    uint16_t s_def_resuid;
    uint16_t s_def_resgid;
    uint32_t s_first_ino;
    uint16_t s_inode_size;
    uint16_t s_block_group_nr;
    uint32_t s_feature_compat;
    uint32_t s_feature_incompat;
    uint32_t s_feature_ro_compat;
    uint8_t  s_uuid[16];
    char     s_volume_name[16];
    char     s_last_mounted[64];
    uint32_t s_algorithm_usage_bitmap;
    uint8_t  s_prealloc_blocks;
    uint8_t  s_prealloc_dir_blocks;
    uint16_t s_reserved_gdt_blocks;
    uint8_t  s_journal_uuid[16];
    uint32_t s_journal_inum;
    uint32_t s_journal_dev;
    uint32_t s_last_orphan;
    uint32_t s_hash_seed[4];
    uint8_t  s_def_hash_version;
    uint8_t  s_jnl_backup_type;
    uint16_t s_desc_size;
    uint32_t s_default_mount_opts;
    uint32_t s_first_meta_bg;
    uint32_t s_mkfs_time;
    uint32_t s_jnl_blocks[17];
    uint32_t s_blocks_count_hi;
    uint32_t s_r_blocks_count_hi;
    uint32_t s_free_blocks_count_hi;
    uint16_t s_min_extra_isize;
    uint16_t s_want_extra_isize;
    uint32_t s_flags;
    uint16_t s_raid_stride;
    uint16_t s_mmp_interval;
    uint64_t s_mmp_block;
    uint32_t s_raid_stripe_width;
    uint8_t  s_log_groups_per_flex;
    uint8_t  s_checksum_type;
    uint8_t  s_encryption_level;
    uint8_t  s_reserved_pad;
    uint64_t s_kbytes_written;
    uint32_t s_snapshot_inum;
    uint32_t s_snapshot_id;
    uint64_t s_snapshot_r_blocks_count;
    uint32_t s_snapshot_list;
    uint32_t s_error_count;
    uint32_t s_first_error_time;
    uint32_t s_first_error_ino;
    uint64_t s_first_error_block;
    uint8_t  s_first_error_func[32];
    uint32_t s_first_error_line;
    uint32_t s_last_error_time;
    uint32_t s_last_error_ino;
    uint32_t s_last_error_line;
    uint64_t s_last_error_block;
    uint8_t  s_last_error_func[32];
    uint8_t  s_mount_opts[64];
    uint32_t s_usr_quota_inum;
    uint32_t s_grp_quota_inum;
    uint32_t s_overhead_blocks;
    uint32_t s_backup_bgs[2];
    uint8_t  s_encrypt_algos[4];
    uint8_t  s_encrypt_pw_salt[16];
    uint32_t s_lpf_ino;
    uint32_t s_prj_quota_inum;
    uint32_t s_checksum_seed;
    uint8_t  s_wtime_hi;
    uint8_t  s_mtime_hi;
    uint8_t  s_mkfs_time_hi;
    uint8_t  s_lastcheck_hi;
    uint8_t  s_first_error_time_hi;
    uint8_t  s_last_error_time_hi;
    uint8_t  s_first_error_errcode;
    uint8_t  s_last_error_errcode;
    uint16_t s_encoding;
    uint16_t s_encoding_flags;
    uint32_t s_orphan_file_inum;
    uint32_t s_reserved[94];
    uint32_t s_checksum;
};

struct GroupDesc {
    uint32_t bg_block_bitmap_lo;
    uint32_t bg_inode_bitmap_lo;
    uint32_t bg_inode_table_lo;
    uint16_t bg_free_blocks_count_lo;
    uint16_t bg_free_inodes_count_lo;
    uint16_t bg_used_dirs_count_lo;
    uint16_t bg_flags;
    uint32_t bg_exclude_bitmap_lo;
    uint16_t bg_block_bitmap_csum_lo;
    uint16_t bg_inode_bitmap_csum_lo;
    uint16_t bg_itable_unused_lo;
    uint16_t bg_checksum;
    uint32_t bg_block_bitmap_hi;
    uint32_t bg_inode_bitmap_hi;
    uint32_t bg_inode_table_hi;
    uint16_t bg_free_blocks_count_hi;
    uint16_t bg_free_inodes_count_hi;
    uint16_t bg_used_dirs_count_hi;
    uint16_t bg_itable_unused_hi;
    uint32_t bg_exclude_bitmap_hi;
    uint16_t bg_block_bitmap_csum_hi;
    uint16_t bg_inode_bitmap_csum_hi;
    uint32_t bg_reserved;
};

struct Inode {
    uint16_t i_mode;
    uint16_t i_uid;
    uint32_t i_size_lo;
    uint32_t i_atime;
    uint32_t i_ctime;
    uint32_t i_mtime;
    uint32_t i_dtime;
    uint16_t i_gid;
    uint16_t i_links_count;
    uint32_t i_blocks_lo;
    uint32_t i_flags;
    uint32_t i_osd1;
    uint8_t  i_block[60];
    uint32_t i_generation;
    uint32_t i_file_acl_lo;
    uint32_t i_size_high;
    uint32_t i_obso_faddr;
    uint8_t  i_osd2[12];
};

struct ExtentHeader {
    uint16_t eh_magic;
    uint16_t eh_entries;
    uint16_t eh_max;
    uint16_t eh_depth;
    uint32_t eh_generation;
};

struct Extent {
    uint32_t ee_block;
    uint16_t ee_len;
    uint16_t ee_start_hi;
    uint32_t ee_start_lo;
};

struct ExtentIdx {
    uint32_t ei_block;
    uint32_t ei_leaf_lo;
    uint16_t ei_leaf_hi;
    uint16_t ei_unused;
};

struct DirEntry {
    uint32_t inode;
    uint16_t rec_len;
    uint8_t  name_len;
    uint8_t  file_type;
};

struct DirEntryTail {
    uint32_t det_reserved_zero1;
    uint16_t det_rec_len;
    uint8_t  det_reserved_zero2;
    uint8_t  det_reserved_ft;
    uint32_t det_checksum;
};

#pragma pack(pop)

static_assert(sizeof(SuperBlock) == 1024, "superblock size");
static_assert(sizeof(GroupDesc) == 64, "group desc size");
static_assert(sizeof(Inode) == 128, "inode size");
static_assert(sizeof(ExtentHeader) == 12, "extent header size");
static_assert(sizeof(Extent) == 12, "extent size");
static_assert(sizeof(ExtentIdx) == 12, "extent index size");
static_assert(sizeof(DirEntry) == 8, "dir entry size");
static_assert(sizeof(DirEntryTail) == 12, "dir entry tail size");

namespace feat {

constexpr uint32_t COMPAT_HAS_JOURNAL   = 0x0004;
constexpr uint32_t COMPAT_EXT_ATTR      = 0x0008;
constexpr uint32_t COMPAT_RESIZE_INODE  = 0x0010;
constexpr uint32_t COMPAT_DIR_INDEX     = 0x0020;

constexpr uint32_t INCOMPAT_COMPRESSION  = 0x0001;
constexpr uint32_t INCOMPAT_FILETYPE     = 0x0002;
constexpr uint32_t INCOMPAT_RECOVER      = 0x0004;
constexpr uint32_t INCOMPAT_JOURNAL_DEV  = 0x0008;
constexpr uint32_t INCOMPAT_META_BG      = 0x0010;
constexpr uint32_t INCOMPAT_EXTENTS      = 0x0040;
constexpr uint32_t INCOMPAT_64BIT        = 0x0080;
constexpr uint32_t INCOMPAT_MMP          = 0x0100;
constexpr uint32_t INCOMPAT_FLEX_BG      = 0x0200;
constexpr uint32_t INCOMPAT_EA_INODE     = 0x0400;
constexpr uint32_t INCOMPAT_DIRDATA      = 0x1000;
constexpr uint32_t INCOMPAT_CSUM_SEED    = 0x2000;
constexpr uint32_t INCOMPAT_LARGEDIR     = 0x4000;
constexpr uint32_t INCOMPAT_INLINE_DATA  = 0x8000;
constexpr uint32_t INCOMPAT_ENCRYPT      = 0x10000;
constexpr uint32_t INCOMPAT_CASEFOLD     = 0x20000;

constexpr uint32_t RO_SPARSE_SUPER   = 0x0001;
constexpr uint32_t RO_LARGE_FILE     = 0x0002;
constexpr uint32_t RO_BTREE_DIR      = 0x0004;
constexpr uint32_t RO_HUGE_FILE      = 0x0008;
constexpr uint32_t RO_GDT_CSUM       = 0x0010;
constexpr uint32_t RO_DIR_NLINK      = 0x0020;
constexpr uint32_t RO_EXTRA_ISIZE    = 0x0040;
constexpr uint32_t RO_QUOTA          = 0x0100;
constexpr uint32_t RO_BIGALLOC       = 0x0200;
constexpr uint32_t RO_METADATA_CSUM  = 0x0400;
constexpr uint32_t RO_READONLY       = 0x1000;
constexpr uint32_t RO_PROJECT        = 0x2000;
constexpr uint32_t RO_VERITY         = 0x4000;
constexpr uint32_t RO_ORPHAN_PRESENT = 0x8000;

}

namespace ino {

constexpr uint32_t INDEX_FL      = 0x00001000;
constexpr uint32_t ENCRYPT_FL    = 0x00000800;
constexpr uint32_t EXTENTS_FL    = 0x00080000;
constexpr uint32_t EA_INODE_FL   = 0x00400000;
constexpr uint32_t INLINE_DATA_FL= 0x10000000;

}

namespace mode {

constexpr uint16_t IFMT  = 0xF000;
constexpr uint16_t IFREG = 0x8000;
constexpr uint16_t IFDIR = 0x4000;
constexpr uint16_t IFLNK = 0xA000;
constexpr uint16_t IFCHR = 0x2000;
constexpr uint16_t IFBLK = 0x6000;
constexpr uint16_t IFIFO = 0x1000;
constexpr uint16_t IFSOCK= 0xC000;

}

constexpr uint16_t SUPER_MAGIC     = 0xEF53;
constexpr uint16_t EXTENT_MAGIC    = 0xF30A;
constexpr uint16_t STATE_VALID_FS  = 0x0001;
constexpr uint16_t STATE_ERROR_FS  = 0x0002;
constexpr uint8_t  DIR_TAIL_TYPE   = 0xDE;
constexpr uint32_t ROOT_INO        = 2;
constexpr uint32_t EXTENT_MAX_LEN  = 32768;

}
