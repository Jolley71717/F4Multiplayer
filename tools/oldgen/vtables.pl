#!/usr/bin/perl
# Every virtual table in a Fallout4.exe, found by its RTTI, as text: the vtables the old game's decompile lacks because
# the RTTI pass never ran on it (tools/oldgen/README.md). Git for Windows has perl. Takes a few seconds.
#
#   perl tools/oldgen/vtables.pl Fallout4.decoded.exe version-1-10-163-0.bin > vtables.tsv
#
# One line per slot: the table's offset, its Address Library id, its class, the offset of the table in the class, the slot
# (hex), the function's offset and its id. The output is made from the game: keep it on your own PC.
use strict;
use warnings;

die "usage: vtables.pl <Fallout4.exe, decoded> <its Address Library file>\n" unless @ARGV == 2;
my ($exe, $lib) = map { my $path = $_; open my $in, '<:raw', $path or die "$path: $!\n"; local $/; <$in> } @ARGV;

my %id;
for my $i (0 .. unpack('Q<', $lib) - 1) {
	my ($number, $offset) = unpack 'Q<Q<', substr($lib, 8 + $i * 16, 16);
	$id{$offset} //= $number;
}

my $pe = unpack 'V', substr($exe, 0x3C, 4);
my $count = unpack 'v', substr($exe, $pe + 6, 2);
my $first = $pe + 24 + unpack('v', substr($exe, $pe + 20, 2));
my $base = unpack 'Q<', substr($exe, $pe + 48, 8);
my %section;
for my $i (0 .. $count - 1) {
	my $at = $first + $i * 40;
	my ($size, $rva, $rawSize, $raw) = unpack 'V4', substr($exe, $at + 8, 16);
	$section{ unpack 'Z8', substr($exe, $at, 8) } = { rva => $rva, size => $rawSize < $size ? $rawSize : $size, raw => $raw };
}
my ($text, $rdata, $data) = map { $section{$_} or die "no $_ section\n" } qw(.text .rdata .data);

sub Inside { my ($rva, $in) = @_; return $rva >= $in->{rva} && $rva < $in->{rva} + $in->{size} }
sub At { my ($rva, $in) = @_; return $rva - $in->{rva} + $in->{raw} }

my @words = unpack 'Q<*', substr($exe, $rdata->{raw}, $rdata->{size} & ~7);
for my $i (0 .. $#words - 1) {
	# A table follows a pointer to its locator: signature 1, and the locator's own offset in its last field.
	my $locator = $words[$i] - $base;
	next unless $words[$i] > $base && Inside($locator, $rdata) && Inside($locator + 23, $rdata);
	my ($signature, $offset, undef, $type, undef, $self) = unpack 'V6', substr($exe, At($locator, $rdata), 24);
	next unless $signature == 1 && $self == $locator && Inside($type, $data);
	my $name = unpack 'Z*', substr($exe, At($type, $data) + 16, 512);
	next unless $name =~ /^\.\?A/;
	my $table = $rdata->{rva} + ($i + 1) * 8;
	for (my $slot = 0; $i + 1 + $slot <= $#words; ++$slot) {
		my $function = $words[$i + 1 + $slot] - $base;
		last unless $words[$i + 1 + $slot] > $base && Inside($function, $text);
		printf "%X\t%s\t%s\t%X\t%X\t%X\t%s\n", $table, $id{$table} // '', $name, $offset, $slot, $function, $id{$function} // '';
	}
}
