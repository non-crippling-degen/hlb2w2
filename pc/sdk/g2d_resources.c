// A G2D file's blocks hold 32-bit offsets where NitroSystem's structures hold pointers. Each block is read here into
// records with the host's layout whose pointers are still offsets, so that NitroSystem's own unpacking, animation and
// rendering run on them unchanged. Every read is checked against the block's length.
#include "gfl/std.h"
#include "nitro/host_g2d.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// What one block's import owns besides its root record
typedef struct Part {
    struct Part *next;
    u64 bytes[];
} Part;

// The header is followed by the root record, as in the file: NitroSystem finds the record at header + 1
typedef struct Resource {
    struct Resource *next;
    void *owner;
    Part *parts;
    NNSG2dBinaryBlockHeader header;
    u64 root[];
} Resource;

static Resource *resources;

// The block being read, its offsets counted from the end of its header
typedef struct {
    Resource *resource;
    const u8 *body;
    size_t length;
} Block;

// Where the next field of a record is
typedef struct {
    const Block *block;
    size_t at;
} Cursor;

static const void *Bytes(const Block *block, size_t offset, size_t size) {
    if (offset > block->length || size > block->length - offset)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid G2D resource range %zu+%zu/%zu", offset, size,
                              block->length);
    return block->body + offset;
}

static u16 Half(Cursor *cursor) {
    u16 value;
    memcpy(&value, Bytes(cursor->block, cursor->at, sizeof(value)), sizeof(value));
    cursor->at += sizeof(value);
    return value;
}

static u32 Word(Cursor *cursor) {
    u32 value;
    memcpy(&value, Bytes(cursor->block, cursor->at, sizeof(value)), sizeof(value));
    cursor->at += sizeof(value);
    return value;
}

// Zeroed memory that lasts as long as the block's resource
static void *New(const Block *block, size_t size) {
    Part *part = calloc(1, sizeof(*part) + size);
    if (!part)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Unable to allocate native G2D resource");
    part->next = block->resource->parts;
    block->resource->parts = part;
    return part->bytes;
}

// NitroSystem's unpacking adds the base back to what is stored here
static void *Relative(const void *target, const void *base) {
    return (void *)((uptr)target - (uptr)base);
}

static void ReadPalette(const Block *block, void *root) {
    NNSG2dPaletteData *palette = root;
    Cursor cursor = { block, 0 };
    palette->fmt = Word(&cursor);
    palette->bExtendedPlt = Word(&cursor);
    palette->szByte = Word(&cursor);
    palette->pRawData = Relative(Bytes(block, Word(&cursor), palette->szByte), palette);
}

static void ReadCharacters(const Block *block, void *root) {
    NNSG2dCharacterData *characters = root;
    Cursor cursor = { block, 0 };
    characters->H = Half(&cursor);
    characters->W = Half(&cursor);
    characters->pixelFmt = Word(&cursor);
    characters->mappingType = Word(&cursor);
    characters->characterFmt = Word(&cursor);
    characters->szByte = Word(&cursor);
    characters->pRawData = Relative(Bytes(block, Word(&cursor), characters->szByte), characters);
}

static void ReadPaletteList(const Block *block, void *root) {
    NNSG2dPaletteCompressInfo *info = root;
    Cursor cursor = { block, 0 };
    info->numPalette = Half(&cursor);
    Half(&cursor);
    info->pPlttIdxTbl = Relative(Bytes(block, Word(&cursor), info->numPalette * sizeof(u16)), info);
}

// The user extended attributes of cells and of animations: a header, then how many entries of how many words each
typedef struct {
    u16 count, words;
    // What the offsets inside count from
    size_t base;
    Cursor entries;
} Attributes;

// Returns the native header, with room for a bank of bankSize after it
static NNSG2dUserExDataBlock *OpenAttributes(const Block *block, u32 offset, size_t bankSize, Attributes *table) {
    Cursor cursor = { block, offset };
    NNSG2dUserExDataBlock *header = New(block, sizeof(*header) + bankSize);
    header->blkTypeID = Word(&cursor);
    header->blkSize = Word(&cursor);
    table->base = cursor.at;
    table->count = Half(&cursor);
    table->words = Half(&cursor);
    table->entries = (Cursor){ block, table->base + Word(&cursor) };
    return header;
}

static u32 *Values(const Attributes *table, u32 offset, const void *bank) {
    return Relative(Bytes(table->entries.block, table->base + offset, table->words * sizeof(u32)), bank);
}

static void *CellAttributes(const Block *block, u32 offset) {
    Attributes table;
    NNSG2dUserExDataBlock *header = OpenAttributes(block, offset, sizeof(NNSG2dUserExCellAttrBank), &table);
    NNSG2dUserExCellAttrBank *bank = (void *)(header + 1);
    NNSG2dUserExCellAttr *cells = New(block, table.count * sizeof(*cells));
    bank->numCells = table.count;
    bank->numAttribute = table.words;
    bank->pCellAttrArray = Relative(cells, bank);
    for (u32 i = 0; i < table.count; i++)
        cells[i].pAttr = Values(&table, Word(&table.entries), bank);
    return header;
}

static void *AnimationAttributes(const Block *block, u32 offset) {
    Attributes table;
    NNSG2dUserExDataBlock *header = OpenAttributes(block, offset, sizeof(NNSG2dUserExAnimAttrBank), &table);
    NNSG2dUserExAnimAttrBank *bank = (void *)(header + 1);
    NNSG2dUserExAnimSequenceAttr *sequences = New(block, table.count * sizeof(*sequences));
    bank->numSequences = table.count;
    bank->numAttribute = table.words;
    bank->pAnmSeqAttrArray = Relative(sequences, bank);
    for (u32 i = 0; i < table.count; i++) {
        sequences[i].numFrames = Half(&table.entries);
        Half(&table.entries);
        sequences[i].pAttr = Values(&table, Word(&table.entries), bank);
        Cursor offsets = { block, table.base + Word(&table.entries) };
        NNSG2dUserExAnimFrameAttr *frames = New(block, sequences[i].numFrames * sizeof(*frames));
        sequences[i].pAnmFrmAttrArray = Relative(frames, bank);
        for (u32 j = 0; j < sequences[i].numFrames; j++)
            frames[j].pAttr = Values(&table, Word(&offsets), bank);
    }
    return header;
}

// The cells and, straight after the last of them, their OAMs: NitroSystem counts each cell's OAM offset from there
static void ReadCells(const Block *block, NNSG2dCellDataBank *bank, u32 offset) {
    bool bounds = (bank->cellBankAttr & NNS_G2D_CELLBK_ATTR_CELLWITHBR) != 0;
    size_t stride = bounds ? sizeof(NNSG2dCellDataWithBR) : sizeof(NNSG2dCellData);
    size_t fileStride = 8 + (bounds ? sizeof(NNSG2dCellBoundingRectS16) : 0);
    size_t oamStart = offset + bank->numCells * fileStride;
    const void *oams = Bytes(block, oamStart, 0);
    size_t oamSize = block->length - oamStart;
    u8 *cells = New(block, bank->numCells * stride + oamSize);
    memcpy(cells + bank->numCells * stride, oams, oamSize);
    bank->pCellDataArrayHead = Relative(cells, bank);
    for (u32 i = 0; i < bank->numCells; i++) {
        Cursor cursor = { block, offset + i * fileStride };
        NNSG2dCellData *cell = (void *)(cells + i * stride);
        cell->numOAMAttrs = Half(&cursor);
        cell->cellAttr = Half(&cursor);
        u32 first = Word(&cursor);
        Bytes(block, oamStart + first, cell->numOAMAttrs * sizeof(NNSG2dCellOAMAttrData));
        cell->pOamAttrArray = (void *)(uptr)first;
        if (bounds)
            memcpy(&((NNSG2dCellDataWithBR *)cell)->boundingRect,
                   Bytes(block, cursor.at, sizeof(NNSG2dCellBoundingRectS16)), sizeof(NNSG2dCellBoundingRectS16));
    }
}

static void *CellTransfers(const Block *block, u32 offset, u16 cells) {
    Cursor cursor = { block, offset };
    NNSG2dVramTransferData *transfer = New(block, sizeof(*transfer));
    transfer->szByteMax = Word(&cursor);
    size_t entries = (size_t)offset + Word(&cursor);
    transfer->pCellTransferDataArray =
        Relative(Bytes(block, entries, cells * sizeof(NNSG2dCellVramTransferData)), transfer);
    return transfer;
}

static void ReadCellBank(const Block *block, void *root) {
    NNSG2dCellDataBank *bank = root;
    Cursor cursor = { block, 0 };
    bank->numCells = Half(&cursor);
    bank->cellBankAttr = Half(&cursor);
    u32 cells = Word(&cursor);
    bank->mappingMode = Word(&cursor);
    u32 transfers = Word(&cursor);
    Word(&cursor); // the cells' names, which nothing reads
    u32 extended = Word(&cursor);
    ReadCells(block, bank, cells);
    if (transfers)
        bank->pVramTransferData = Relative(CellTransfers(block, transfers, bank->numCells), bank);
    if (extended)
        bank->pExtendedData = Relative(CellAttributes(block, extended), bank);
}

static size_t ContentSize(u32 type) {
    static const size_t sizes[] = {
        [NNS_G2D_ANIMELEMENT_INDEX] = sizeof(u16),
        [NNS_G2D_ANIMELEMENT_INDEX_SRT] = sizeof(NNSG2dAnimDataSRT),
        [NNS_G2D_ANIMELEMENT_INDEX_T] = sizeof(NNSG2dAnimDataT),
    };
    if ((type & 0xff) >= sizeof(sizes) / sizeof(sizes[0])) {
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid G2D animation element type");
        return 0;
    }
    return sizes[type & 0xff];
}

// A frame in the file is its content's offset, its duration and two bytes of padding
enum { FILE_FRAME_SIZE = 8 };

// Where an animation bank's parts are, in the file and in the native records
typedef struct {
    u32 fileFrames, fileContents, total;
    NNSG2dAnimFrameData *frames;
    // NitroSystem reads every element through the largest type, a two-byte index too, so each gets that type's room
    NNSG2dAnimDataSRT *contents;
} AnimationFrames;

// One sequence's record, and the contents of the frames it plays
static void ReadSequence(const Block *block, Cursor *cursor, const AnimationFrames *bank,
                         NNSG2dAnimSequenceData *sequence) {
    sequence->numFrames = Half(cursor);
    sequence->loopStartFrameIdx = Half(cursor);
    sequence->animType = Word(cursor);
    sequence->playMode = Word(cursor);
    u32 offset = Word(cursor);
    u32 first = offset / FILE_FRAME_SIZE;
    if (offset % FILE_FRAME_SIZE || first > bank->total || sequence->numFrames > bank->total - first)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid G2D animation frame range");
    sequence->pAnmFrameArray = Relative(bank->frames + first, bank->frames);
    size_t size = ContentSize(sequence->animType);
    for (u32 i = first; i < first + sequence->numFrames; i++) {
        Cursor frame = { block, (size_t)bank->fileFrames + i * FILE_FRAME_SIZE };
        memcpy(&bank->contents[i], Bytes(block, (size_t)bank->fileContents + Word(&frame), size), size);
    }
}

static void ReadAnimationBank(const Block *block, void *root) {
    NNSG2dAnimBankData *bank = root;
    Cursor cursor = { block, 0 };
    bank->numSequences = Half(&cursor);
    bank->numTotalFrames = Half(&cursor);
    u32 fileSequences = Word(&cursor);
    AnimationFrames parts = { .total = bank->numTotalFrames };
    parts.fileFrames = Word(&cursor);
    parts.fileContents = Word(&cursor);
    Word(&cursor); // the sequences' names, which nothing reads
    u32 extended = Word(&cursor);
    NNSG2dAnimSequenceData *sequences = New(block, bank->numSequences * sizeof(*sequences));
    parts.frames = New(block, parts.total * sizeof(*parts.frames));
    parts.contents = New(block, parts.total * sizeof(*parts.contents));
    bank->pSequenceArrayHead = Relative(sequences, bank);
    bank->pFrameArrayHead = Relative(parts.frames, bank);
    bank->pAnimContents = Relative(parts.contents, bank);
    Cursor records = { block, fileSequences };
    for (u32 i = 0; i < bank->numSequences; i++)
        ReadSequence(block, &records, &parts, &sequences[i]);
    for (u32 i = 0; i < parts.total; i++) {
        Cursor frame = { block, (size_t)parts.fileFrames + i * FILE_FRAME_SIZE + sizeof(u32) };
        parts.frames[i].frames = Half(&frame);
        parts.frames[i].pContent = Relative(&parts.contents[i], parts.contents);
    }
    if (extended)
        bank->pExtendedData = Relative(AnimationAttributes(block, extended), bank);
}

static void ReadMultiCellBank(const Block *block, void *root) {
    NNSG2dMultiCellDataBank *bank = root;
    Cursor cursor = { block, 0 };
    bank->numMultiCellData = Half(&cursor);
    Half(&cursor);
    u32 fileCells = Word(&cursor);
    u32 hierarchy = Word(&cursor);
    Word(&cursor); // the multi-cells' names, which nothing reads
    u32 extended = Word(&cursor);
    NNSG2dMultiCellData *cells = New(block, bank->numMultiCellData * sizeof(*cells));
    bank->pMultiCellDataArray = Relative(cells, bank);
    bank->pHierarchyDataArray = Relative(Bytes(block, hierarchy, 0), bank);
    Cursor records = { block, fileCells };
    for (u32 i = 0; i < bank->numMultiCellData; i++) {
        cells[i].numNodes = Half(&records);
        cells[i].numCellAnim = Half(&records);
        u32 first = Word(&records);
        Bytes(block, (size_t)hierarchy + first, cells[i].numNodes * sizeof(NNSG2dMultiCellHierarchyData));
        cells[i].pHierDataArray = (void *)(uptr)first;
    }
    if (extended)
        bank->pExtendedData = Relative(CellAttributes(block, extended), bank);
}

typedef struct {
    u32 kind;
    size_t rootSize;
    void (*read)(const Block *block, void *root);
} BlockKind;

static const BlockKind blockKinds[] = {
    { NNS_G2D_BINBLK_SIG_PALETTEDATA, sizeof(NNSG2dPaletteData), ReadPalette },
    { NNS_G2D_BINBLK_SIG_CHARACTERDATA, sizeof(NNSG2dCharacterData), ReadCharacters },
    { NNS_G2D_BINBLK_SIG_PALETTECOMPINFO, sizeof(NNSG2dPaletteCompressInfo), ReadPaletteList },
    { NNS_G2D_BLKSIG_CELLBANK, sizeof(NNSG2dCellDataBank), ReadCellBank },
    { NNS_G2D_BLKSIG_ANIMBANK, sizeof(NNSG2dAnimBankData), ReadAnimationBank },
    { NNS_G2D_BLKSIG_MULTICELLBANK, sizeof(NNSG2dMultiCellDataBank), ReadMultiCellBank },
};

NNSG2dBinaryBlockHeader *PcG2d_ImportBlock(void *owner, const NNSG2dBinaryBlockHeader *block) {
    // A screen holds no offsets and is used where it lies
    if (block->kind == NNS_G2D_BINBLK_SIG_SCRDATA)
        return (NNSG2dBinaryBlockHeader *)block;
    if (block->size < sizeof(*block) || block->size > 64 * 1024 * 1024)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid G2D block size");
    const BlockKind *kind = blockKinds;
    const BlockKind *end = blockKinds + sizeof(blockKinds) / sizeof(blockKinds[0]);
    while (kind != end && kind->kind != block->kind)
        kind++;
    if (kind == end) {
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Native layout for G2D block 0x%08x is not implemented", block->kind);
        return NULL;
    }
    Resource *resource = calloc(1, sizeof(*resource) + kind->rootSize);
    if (!resource)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Unable to allocate native G2D resource");
    resource->owner = owner;
    resource->header = *block;
    resource->next = resources;
    resources = resource;
    Block source = { resource, (const u8 *)(block + 1), block->size - sizeof(*block) };
    kind->read(&source, resource->root);
    return &resource->header;
}

static void Free(Resource *resource) {
    while (resource->parts) {
        Part *part = resource->parts;
        resource->parts = part->next;
        free(part);
    }
    free(resource);
}

void PcG2d_Release(void *owner) {
    for (Resource **link = &resources; *link;) {
        Resource *resource = *link;
        if (resource->owner != owner) {
            link = &resource->next;
            continue;
        }
        *link = resource->next;
        Free(resource);
    }
}
