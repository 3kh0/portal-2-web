package main

import (
	"crypto/sha256"
	"encoding/binary"
	"fmt"
	"strings"
)

const playerIDBase = uint64(0x0110000100000000) | 0xF0000000

type person struct {
	ID   uint64
	Name string
}

func playerID(key string) uint64 {
	sum := sha256.Sum256([]byte(key))
	return playerIDBase | uint64(binary.LittleEndian.Uint32(sum[:])&0x0fffffff)
}

func playerName(wanted string, id uint64) string {
	name := strings.Map(func(c rune) rune {
		if c < ' ' || c == 127 || strings.ContainsRune("\"\\%;", c) {
			return -1
		}
		return c
	}, wanted)
	name = strings.TrimSpace(name)
	if runes := []rune(name); len(runes) > 24 {
		name = string(runes[:24])
	}
	if name == "" {
		name = fmt.Sprintf("Test Subject %04d", id%10000)
	}
	return name
}
